// SPDX-License-Identifier: GPL-3.0-only
//! Isolated per-call process. Only an ephemeral allocation and local controls
//! cross stdin. The private status pipe includes the current call privacy code
//! for the desktop. It never contains authentication tokens or audio samples.
mod audio;
mod endpoint;
mod group;
mod media;
mod trust;
mod wire;

use serde_json::Value;
use std::{
    collections::HashMap,
    io::{self, BufRead, Read},
    net::Shutdown,
    os::unix::net::UnixStream,
    sync::{
        atomic::{AtomicBool, AtomicU64, AtomicU8, Ordering},
        Arc, Mutex,
    },
    thread,
};
use zeroize::Zeroize;
type Result<T> = std::result::Result<T, &'static str>;
const MUTED: u8 = 1;
const DEAF: u8 = 2;
const STOP: u8 = 4;
const HOLD: u8 = 8;

fn boot_ms() -> u64 {
    let mut t = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    unsafe { libc::clock_gettime(libc::CLOCK_BOOTTIME, &mut t) };
    t.tv_sec as u64 * 1000 + t.tv_nsec as u64 / 1_000_000
}
#[derive(Default)]
struct Changes {
    routes: Option<(String, String)>,
    volumes: HashMap<u64, u16>,
    proof: Option<trust::Proof>,
    roster: Option<Vec<u64>>,
}
#[derive(Default)]
struct Controls {
    mode: AtomicU8,
    // An EOF wakes the voice socket poll as soon as the controller exits.
    stop_signal: Option<(UnixStream, UnixStream)>,
    hold_until: AtomicU64,
    // The transport alone publishes a new nonzero generation when secure.
    // The ordered stdin reader can request one, but cannot open this gate.
    ready_generation: AtomicU64,
    challenge: AtomicU64,
    requested_generation: AtomicU64,
    roster_pending: AtomicBool,
    dirty: AtomicBool,
    pending: Mutex<Changes>,
}
impl Controls {
    fn new() -> Self {
        Self {
            mode: AtomicU8::new(MUTED),
            stop_signal: UnixStream::pair().ok(),
            ..Self::default()
        }
    }
    fn stop(&self) {
        self.mode.store(STOP | MUTED | DEAF, Ordering::SeqCst);
        if let Some((_, tx)) = &self.stop_signal {
            let _ = tx.shutdown(Shutdown::Write);
        }
    }
    fn current(&self) -> u8 {
        let mode = self.mode.load(Ordering::SeqCst);
        let ready = self.ready_generation.load(Ordering::SeqCst);
        if self.roster_pending.load(Ordering::SeqCst)
            || ready == 0 || ready != self.requested_generation.load(Ordering::SeqCst) {
            return (mode & (DEAF | STOP)) | MUTED;
        }
        if mode != HOLD {
            return mode;
        }
        if boot_ms() < self.hold_until.load(Ordering::SeqCst) {
            0
        } else {
            MUTED
        }
    }
    fn command(&self, cmd: &str) -> bool {
        let mode = match cmd {
            "muted" => MUTED,
            _ if cmd.starts_with("talk ") || cmd.starts_with("hold ") => {
                let Some((verb, generation)) = cmd.split_once(' ') else {
                    return false;
                };
                let Ok(generation) = generation.parse::<u64>() else {
                    return false;
                };
                if generation == 0 || generation != self.ready_generation.load(Ordering::SeqCst) {
                    return true; // Discard a delayed command from an earlier group.
                }
                if verb == "hold" {
                    self.hold_until.store(boot_ms() + 800, Ordering::SeqCst);
                }
                // Even if the transport rekeys between checking and writing,
                // current() always requires this exact generation.
                self.requested_generation.store(generation, Ordering::SeqCst);
                if verb == "hold" { HOLD } else { 0 }
            }
            "deaf" => MUTED | DEAF,
            _ => {
                let Ok(v) = serde_json::from_str::<Value>(cmd) else {
                    return false;
                };
                let mut next = self.pending.lock().unwrap();
                if let Some(list) = v.get("roster") {
                    let Ok(roster) = trust::roster(list) else { return false };
                    // An in-flight verification may still publish a generation.
                    // Keep capture blocked until the transport takes this roster.
                    self.roster_pending.store(true, Ordering::SeqCst);
                    self.ready_generation.store(0, Ordering::SeqCst);
                    next.roster = Some(roster);
                    next.proof = None;
                } else if let Some(code) = v["verify"].as_str() {
                    let number = |k: &str| v[k].as_str()?.parse::<u64>().ok().filter(|n| *n > 0);
                    let (Some(serial), Some(peer)) = (number("serial"), number("peer")) else {
                        return false;
                    };
                    if code.len() != 45 || !code.bytes().all(|b| b.is_ascii_digit()) {
                        return false;
                    }
                    if serial != self.challenge.load(Ordering::SeqCst) {
                        return true;
                    }
                    next.proof = Some(trust::Proof { serial, peer, digits: code.into() });
                } else if let (Some(input), Some(output)) = (v["input"].as_str(), v["output"].as_str()) {
                    if !audio::valid_name(input) || !audio::valid_name(output) {
                        return false;
                    }
                    self.mode.fetch_or(MUTED, Ordering::SeqCst);
                    next.routes = Some((input.into(), output.into()));
                } else if let (Some(id), Some(level)) = (
                    v["user"].as_str().and_then(|s| s.parse::<u64>().ok()),
                    v["volume"].as_u64(),
                ) {
                    if id == 0 || level > 200 {
                        return false;
                    }
                    if next.volumes.len() < 512 || next.volumes.contains_key(&id) {
                        next.volumes.insert(id, level as u16);
                    }
                } else {
                    return false;
                }
                self.dirty.store(true, Ordering::Release);
                return true;
            }
        };
        self.mode.store(mode, Ordering::SeqCst);
        true
    }
    fn take(&self) -> Option<Changes> {
        if !self.dirty.swap(false, Ordering::AcqRel) {
            return None;
        }
        let mut next = self.pending.lock().unwrap();
        if next.roster.is_some() {
            self.ready_generation.store(0, Ordering::SeqCst);
            self.roster_pending.store(false, Ordering::SeqCst);
        }
        Some(std::mem::take(&mut *next))
    }
}
fn line() -> Option<String> {
    let mut s = String::new();
    io::stdin().lock().take(16384).read_line(&mut s).ok()?;
    if !s.ends_with('\n') {
        return None;
    }
    s.pop();
    Some(s)
}
fn run() -> Result<()> {
    let mut first = line().ok_or("setup")?;
    let request: Value = serde_json::from_str(&first).map_err(|_| "setup")?;
    first.zeroize();
    if std::env::args().nth(1).as_deref() == Some("--mic-test") {
        return audio::meter(request["input"].as_str().ok_or("input")?);
    }
    let control = Arc::new(Controls::new());
    let flag = control.clone();
    thread::spawn(move || {
        while let Some(cmd) = line() {
            if !flag.command(&cmd) {
                break;
            }
        }
        flag.stop();
    });
    wire::call(request, control)
}
fn main() {
    unsafe {
        libc::prctl(libc::PR_SET_DUMPABLE, 0, 0, 0, 0);
        libc::prctl(libc::PR_SET_PDEATHSIG, libc::SIGTERM, 0, 0, 0);
    }
    if std::env::args().nth(1).as_deref() == Some("--check") {
        if !endpoint::self_check() {
            std::process::exit(1);
        }
        if cfg!(feature = "microcord") {
            println!("microcord-worker");
        } else {
            println!("xiscord-3-guild-audio-v3");
        }
        return;
    }
    std::env::set_var("RAYON_NUM_THREADS", "2");
    std::panic::set_hook(Box::new(|_| {}));
    if let Err(reason) = run() {
        println!("failed {reason}");
        std::process::exit(1)
    }
}
#[cfg(test)]
mod tests;
