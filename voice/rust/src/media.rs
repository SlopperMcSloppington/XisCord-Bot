// SPDX-License-Identifier: GPL-3.0-only
//! The DAVE implementation owns all MLS and per-sender keys. The separate
//! transport cipher protects the RTP envelope. No plaintext fallback path.
use crate::audio::{Decoder, Encoder, Frame};
use chacha20poly1305::{
    aead::{Aead, Payload},
    KeyInit, XChaCha20Poly1305, XNonce,
};
use davey::{DaveSession, MediaType, ProposalsOperationType};
use std::{
    collections::{HashMap, VecDeque},
    num::NonZeroU16,
    time::{Duration, Instant},
};
type Result<T> = std::result::Result<T, &'static str>;

pub fn session(user: u64, channel: u64) -> Result<DaveSession> {
    DaveSession::new(NonZeroU16::new(1).unwrap(), user, channel, None).map_err(|_| "encryption")
}
pub fn proposals(s: &mut DaveSession, payload: &[u8], members: &[u64]) -> Result<Option<Vec<u8>>> {
    let Some((&kind, body)) = payload.split_first() else {
        return Err("encryption");
    };
    let op = match kind {
        0 => ProposalsOperationType::APPEND,
        1 => ProposalsOperationType::REVOKE,
        _ => return Err("encryption"),
    };
    let Some(update) = s
        .process_proposals(op, body, Some(members))
        .map_err(|_| "encryption")?
    else {
        return Ok(None);
    };
    let mut bytes = vec![28];
    bytes.extend(update.commit);
    if let Some(w) = update.welcome {
        bytes.extend(w)
    }
    Ok(Some(bytes))
}
pub fn transition(
    s: &mut DaveSession,
    welcome: bool,
    id: u16,
    body: &[u8],
    members: &[u64],
) -> Result<bool> {
    if welcome {
        s.process_welcome(body, Some(members))
            .map_err(|_| "encryption")?;
    } else if !s.process_commit(body).map_err(|_| "encryption")? {
        return Ok(false);
    }
    s.prepare_transition(id, 1).map_err(|_| "encryption")?;
    Ok(true)
}

struct Speaker {
    decoder: Decoder,
    queue: VecDeque<(u16, Vec<u8>)>,
    last: Instant,
    next: Option<u16>,
    misses: u8,
    talking: u8,
}
impl Speaker {
    fn new() -> Result<Self> {
        Ok(Self {
            decoder: Decoder::new()?,
            queue: VecDeque::with_capacity(8),
            last: Instant::now(),
            next: None,
            misses: 0,
            talking: 0,
        })
    }
    fn push(&mut self, seq: u16, packet: Vec<u8>) {
        if self.last.elapsed() > Duration::from_millis(240) {
            self.next = None;
            self.queue.clear();
        }
        if let Some(next) = self.next {
            let dist = seq.wrapping_sub(next) as i16;
            if dist < 0 {
                return;
            }
            if dist > 12 {
                self.queue.clear();
                self.next = None;
            }
        }
        if self.queue.iter().any(|(n, _)| *n == seq) {
            return;
        }
        let pos = self
            .queue
            .iter()
            .position(|(n, _)| (seq.wrapping_sub(*n) as i16) < 0)
            .unwrap_or(self.queue.len());
        self.queue.insert(pos, (seq, packet));
        if self.queue.len() > 8 {
            self.queue.pop_front();
            self.next = self.queue.front().map(|v| v.0);
        }
        self.last = Instant::now();
    }
    fn pop(&mut self) -> Option<Frame> {
        if self.next.is_none()
            && self.queue.len() < 2
            && self.last.elapsed() < Duration::from_millis(40)
        {
            return None;
        }
        let first = self.queue.front()?.0;
        let seq = self.next.unwrap_or(first);
        if first != seq && self.misses < 2 {
            self.misses += 1;
            self.next = Some(seq.wrapping_add(1));
            return self.decoder.decode(&[]);
        }
        self.misses = 0;
        self.next = Some(first.wrapping_add(1));
        self.decoder.decode(&self.queue.pop_front()?.1)
    }
}
pub struct Media {
    cipher: XChaCha20Poly1305,
    encoder: Encoder,
    ssrc: u32,
    nonce: u32,
    seq: u16,
    timestamp: u32,
    owners: HashMap<u32, u64>,
    speakers: HashMap<u32, Speaker>,
    gains: HashMap<u64, u16>,
}
impl Media {
    pub fn new(ssrc: u32, key: &[u8; 32]) -> Result<Self> {
        let mut seed = [0; 6];
        getrandom::fill(&mut seed).map_err(|_| "random")?;
        Ok(Self {
            cipher: XChaCha20Poly1305::new(key.into()),
            encoder: Encoder::new()?,
            ssrc,
            nonce: 0,
            seq: u16::from_be_bytes([seed[0], seed[1]]),
            timestamp: u32::from_be_bytes(seed[2..].try_into().unwrap()),
            owners: HashMap::new(),
            speakers: HashMap::new(),
            gains: HashMap::new(),
        })
    }
    #[cfg(test)]
    pub fn fixture_sender(&mut self) {
        // Use a disjoint packet counter range for the simulated server.
        self.nonce = 1 << 31;
    }
    pub fn speaker(&mut self, ssrc: u32, uid: u64) {
        if self.owners.len() >= 512 && !self.owners.contains_key(&ssrc) {
            return;
        }
        if self.owners.insert(ssrc, uid) != Some(uid) {
            self.speakers.remove(&ssrc);
        }
    }
    pub fn forget(&mut self, uid: u64) {
        self.gains.remove(&uid);
        self.owners.retain(|_, v| *v != uid);
        self.speakers.retain(|s, _| self.owners.contains_key(s));
    }
    pub fn clear(&mut self) {
        self.speakers.clear();
    }
    pub fn advance(&mut self, count: u32) {
        self.timestamp = self.timestamp.wrapping_add(960u32.wrapping_mul(count));
    }
    pub fn send(&mut self, dave: &mut DaveSession, frame: Option<&Frame>) -> Result<Vec<u8>> {
        if !dave.can_encrypt() {
            return Err("encryption");
        }
        let data = if let Some(f) = frame {
            self.encoder.encode(f).ok_or("codec")?
        } else {
            &[0xf8, 0xff, 0xfe]
        };
        let data = dave.encrypt_opus(data).map_err(|_| "encryption")?;
        // Reserve the header, payload, transport tag and counter up front.
        let mut out = Vec::with_capacity(data.len() + 32);
        out.extend([0x80, 0x78]);
        out.extend(self.seq.to_be_bytes());
        out.extend(self.timestamp.to_be_bytes());
        out.extend(self.ssrc.to_be_bytes());
        let mut nonce = XNonce::default();
        nonce[..4].copy_from_slice(&self.nonce.to_be_bytes());
        self.nonce = self.nonce.checked_add(1).ok_or("encryption")?;
        let encrypted = self
            .cipher
            .encrypt(
                &nonce,
                Payload {
                    msg: &data,
                    aad: &out,
                },
            )
            .map_err(|_| "encryption")?;
        out.extend(encrypted);
        out.extend(&nonce[..4]);
        self.seq = self.seq.wrapping_add(1);
        Ok(out)
    }
    pub fn receive(&mut self, dave: &mut DaveSession, packet: &[u8]) -> Option<()> {
        if packet.len() < 33
            || packet.len() > 4096
            || packet[0] >> 6 != 2
            || packet[1] & 127 != 120
            || !dave.can_encrypt()
        {
            return None;
        }
        let seq = u16::from_be_bytes(packet[2..4].try_into().ok()?);
        let ssrc = u32::from_be_bytes(packet[8..12].try_into().ok()?);
        let uid = *self.owners.get(&ssrc)?;
        if uid == dave.user_id() {
            return None;
        }
        let mut start = 12 + 4 * usize::from(packet[0] & 15);
        let mut skip = 0;
        if packet[0] & 16 != 0 {
            let ext = packet.get(start..start + 4)?;
            skip = 4 * usize::from(u16::from_be_bytes([ext[2], ext[3]]));
            start += 4;
        }
        let end = packet.len() - 4;
        if end <= start + 16 {
            return None;
        }
        let mut nonce = XNonce::default();
        nonce[..4].copy_from_slice(&packet[end..]);
        let mut body = self
            .cipher
            .decrypt(
                &nonce,
                Payload {
                    msg: &packet[start..end],
                    aad: &packet[..start],
                },
            )
            .ok()?;
        if packet[0] & 32 != 0 {
            let n = *body.last()? as usize;
            if n == 0 {
                return None;
            }
            body.truncate(body.len().checked_sub(n)?);
        }
        let inner = body.get(skip..)?;
        if inner.is_empty() || inner.len() > 1600 {
            return None;
        }
        let data = dave.decrypt(uid, MediaType::AUDIO, inner).ok()?;
        if data.is_empty() || data.len() > 1275 {
            return None;
        }
        if !self.speakers.contains_key(&ssrc) {
            if self.speakers.len() >= 12 {
                return None;
            }
            self.speakers.insert(ssrc, Speaker::new().ok()?);
        }
        self.speakers.get_mut(&ssrc)?.push(seq, data);
        Some(())
    }
    pub fn volume(&mut self, uid: u64, percent: u16) {
        if percent == 100 {
            self.gains.remove(&uid);
        } else if self.gains.len() < 512 || self.gains.contains_key(&uid) {
            self.gains.insert(uid, percent.min(200));
        }
    }
    pub fn active(&self, ids: &mut Vec<u64>) {
        for (stream, speaker) in &self.speakers {
            if speaker.talking != 0 {
                if let Some(&uid) = self.owners.get(stream) {
                    ids.push(uid);
                }
            }
        }
    }
    pub fn mix(&mut self) -> Frame {
        let mut out = [0i32; 960];
        self.speakers
            .retain(|_, s| s.last.elapsed() < Duration::from_secs(3));
        for (stream, speaker) in &mut self.speakers {
            speaker.talking = speaker.talking.saturating_sub(1);
            if let Some(f) = speaker.pop() {
                // Detect activity before local gain so a locally silenced
                // participant still has an accurate speaking indicator.
                if crate::audio::peak(&f) > 450 {
                    speaker.talking = 13;
                }
                let gain = self
                    .owners
                    .get(stream)
                    .and_then(|id| self.gains.get(id))
                    .copied()
                    .unwrap_or(100);
                if gain == 0 {
                    continue;
                }
                for (v, x) in out.iter_mut().zip(f) {
                    *v += if gain == 100 {
                        i32::from(x)
                    } else {
                        i32::from(x) * i32::from(gain) / 100
                    };
                }
            }
        }
        out.map(|x| x.clamp(i16::MIN as i32, i16::MAX as i32) as i16)
    }
}
