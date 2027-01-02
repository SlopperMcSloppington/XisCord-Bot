// SPDX-License-Identifier: GPL-3.0-only
//! The voice service is not an identity authority. The main Gateway limits
//! eligible IDs, but even it cannot authorize audio. For each new group the
//! operator must supply every peer's DAVE verification code independently.
use crate::Result;
use davey::DaveSession;
use serde_json::Value;

pub fn roster(list: &Value) -> Result<Vec<u64>> {
    let ids = list.as_array().ok_or("roster")?;
    if ids.is_empty() || ids.len() > 512 {
        return Err("roster");
    }
    let mut out = Vec::with_capacity(ids.len());
    for raw in ids {
        let uid = raw.as_str().and_then(|s| s.parse::<u64>().ok()).ok_or("roster")?;
        if uid == 0 {
            return Err("roster");
        }
        out.push(uid);
    }
    out.sort_unstable();
    if out.windows(2).any(|w| w[0] == w[1]) {
        return Err("roster");
    }
    Ok(out)
}

pub struct Proof {
    pub serial: u64,
    pub peer: u64,
    pub digits: String,
}

#[derive(Default)]
pub struct Check {
    serial: u64,
    pending: Vec<u64>,
    total: usize,
    code: String,
}

impl Check {
    pub fn serial(&self) -> u64 {
        self.serial
    }
    pub fn active(&self) -> bool {
        self.total > 0
    }
    pub fn verified(&self) -> bool {
        self.active() && self.pending.is_empty()
    }
    pub fn clear(&mut self) {
        self.total = 0;
        self.pending.clear();
        self.code.clear();
    }
    pub fn begin(&mut self, session: &DaveSession, allowed: &[u64], present: &[u64]) -> Result<bool> {
        self.clear();
        let Some(mut actual) = session.get_user_ids() else {
            return Ok(false);
        };
        actual.sort_unstable();
        // Reject hidden or duplicate MLS members, including extra devices
        // with the same numeric identity. Never approve a partial roster.
        if actual.len() < 2 || actual != allowed || !actual.contains(&session.user_id())
            || actual.windows(2).any(|w| w[0] == w[1])
            || present.len() != actual.len() || !actual.iter().all(|u| present.contains(u))
        {
            return Ok(false);
        }
        let code = session.voice_privacy_code().ok_or("encryption")?;
        if code.len() != 30 || !code.bytes().all(|b| b.is_ascii_digit()) {
            return Err("encryption");
        }
        self.serial = self.serial.checked_add(1).ok_or("protocol")?;
        self.code = code.into();
        self.pending = actual.into_iter().rev().filter(|id| *id != session.user_id()).collect();
        self.total = self.pending.len();
        Ok(true)
    }
    pub fn request(&self) {
        if let Some(uid) = self.pending.last() {
            println!("check {} {uid} {} {} {}", self.serial, self.total + 1 - self.pending.len(),
                     self.total, self.code);
        }
    }
    pub fn submit(&mut self, session: &DaveSession, proof: Proof) -> Result<()> {
        if proof.serial != self.serial || self.pending.last() != Some(&proof.peer) {
            return Ok(());
        }
        if session.voice_privacy_code() != Some(self.code.as_str()) {
            return Err("encryption");
        }
        // Compute exactly one comparison on local input. No codes are
        // persisted, logged or sent to Discord.
        let expected = session.get_verification_code(proof.peer).map_err(|_| "encryption")?;
        if proof.digits != expected {
            println!("mismatch {} {}", self.serial, proof.peer);
            return Ok(());
        }
        self.pending.pop();
        self.request();
        Ok(())
    }
}
