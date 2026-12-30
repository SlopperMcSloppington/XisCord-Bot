// SPDX-License-Identifier: GPL-3.0-only
//! DAVE signalling state scoped to one voice WebSocket.
//! The DAVE library handles group membership, validation and encryption.
use crate::{media, Result};
use davey::DaveSession;
use std::time::{Duration, Instant};

const RETRY_WINDOW: Duration = Duration::from_secs(15);
const MAX_RETRIES: usize = 2;

pub(crate) struct Group {
    pub session: DaveSession,
    pending: Option<u16>,
    established: bool,
    refreshing: bool,
    rejected: Vec<u16>,
    deadline: Option<Instant>,
}

impl Group {
    pub fn new(user: u64, channel: u64) -> Result<Self> {
        Ok(Self {
            session: media::session(user, channel)?,
            pending: None,
            established: false,
            refreshing: false,
            rejected: Vec::new(),
            deadline: None,
        })
    }

    // When the last peer leaves the Gateway need not resend opcode 25.
    // Reinit preserves the verified external sender on this connection.
    // The library can retain old ratchets temporarily, so require a new
    // validated commit/welcome before enabling either direction of audio.
    pub fn reset(&mut self) -> Result<()> {
        self.pending = None;
        self.established = false;
        self.refreshing = true;
        let s = &mut self.session;
        s.reinit(s.protocol_version(), s.user_id(), s.channel_id(), None)
            .map_err(|_| "encryption")
    }

    pub fn prepare(&mut self, tr: u16) -> Result<()> {
        self.session.prepare_transition(tr, 1).map_err(|_| "transition")?;
        self.pending = (tr != 0).then_some(tr);
        Ok(())
    }

    pub fn accept(&mut self, welcome: bool, tr: u16, data: &[u8], members: &[u64]) -> Result<bool> {
        if !media::transition(&mut self.session, welcome, tr, data, members)? {
            return Ok(false);
        }
        self.pending = (tr != 0).then_some(tr);
        self.established = true;
        Ok(true)
    }

    pub fn execute(&mut self, tr: u16) -> Result<()> {
        // Transition zero was applied during prepare. An invalid transition
        // may time out on the server while a replacement is being negotiated.
        if tr == 0 || (self.pending != Some(tr) && self.rejected.contains(&tr)) {
            return Ok(());
        }
        if self.pending != Some(tr)
            || !self.session.execute_transition(tr).map_err(|_| "transition")?
        {
            return Err("transition");
        }
        self.pending = None;
        Ok(())
    }

    pub fn reject(&mut self, tr: u16) -> Result<()> {
        if self.rejected.len() >= MAX_RETRIES {
            return Err("group-limit");
        }
        self.rejected.push(tr);
        self.reset()
    }

    pub fn is_secure(&self, participants: usize) -> bool {
        participants >= 2 && self.established && self.pending.is_none() && self.session.can_encrypt()
    }

    // Do not time out a person sitting alone. Bound every insecure state once
    // there is another participant, even if the voice socket becomes quiet.
    pub fn poll(&mut self, now: Instant, participants: usize) -> Result<Option<Instant>> {
        if self.is_secure(participants) {
            if self.refreshing {
                println!("group-restored");
            }
            self.refreshing = false;
            self.rejected.clear();
            self.deadline = None;
        } else if participants < 2 {
            self.deadline = None;
        } else {
            let end = self.deadline.get_or_insert(now + RETRY_WINDOW);
            if now >= *end {
                return Err("group-timeout");
            }
        }
        Ok(self.deadline)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn initial_and_pending_security_are_bounded_but_an_empty_room_can_wait() {
        let mut group = Group::new(21, 42).unwrap();
        let now = Instant::now();
        assert!(group.poll(now, 1).unwrap().is_none());

        let initial_deadline = now + RETRY_WINDOW;
        assert_eq!(group.poll(now, 2).unwrap(), Some(initial_deadline));
        group.pending = Some(17);
        assert_eq!(
            group.poll(now + Duration::from_secs(1), 2).unwrap(),
            Some(initial_deadline)
        );

        assert!(group.poll(now + Duration::from_secs(2), 1).unwrap().is_none());
        let pending_start = now + Duration::from_secs(3);
        assert_eq!(
            group.poll(pending_start, 2).unwrap(),
            Some(pending_start + RETRY_WINDOW)
        );
        assert_eq!(
            group.poll(pending_start + RETRY_WINDOW, 2).unwrap_err(),
            "group-timeout"
        );
    }

    #[test]
    fn recovery_is_bounded_but_an_empty_room_can_wait() {
        let mut group = Group::new(21, 42).unwrap();
        let now = Instant::now();
        group.reject(17).unwrap();
        assert!(group.poll(now, 1).unwrap().is_none());
        let later = now + RETRY_WINDOW * 10;
        assert_eq!(group.poll(later, 2).unwrap(), Some(later + RETRY_WINDOW));
        group.reject(18).unwrap();
        assert!(group.execute(17).is_ok());
        assert_eq!(group.execute(99).unwrap_err(), "transition");
        assert!(!group.is_secure(2));
        assert_eq!(group.reject(19).unwrap_err(), "group-limit");
        assert_eq!(group.poll(later + RETRY_WINDOW, 2).unwrap_err(), "group-timeout");
    }
}
