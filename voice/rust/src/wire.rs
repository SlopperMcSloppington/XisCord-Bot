// SPDX-License-Identifier: GPL-3.0-only
use crate::{
    audio::Devices,
    media::{self, Media},
    trust::Policy,
    Controls, Result, DEAF, MUTED, STOP,
};
use serde_json::{json, Value as V};
use std::{
    io::{ErrorKind, Read, Write},
    net::{IpAddr, SocketAddr, TcpStream, ToSocketAddrs, UdpSocket},
    os::fd::AsRawFd,
    sync::{atomic::Ordering, Arc},
    time::{Duration, Instant, SystemTime, UNIX_EPOCH},
};
use tungstenite::{protocol::WebSocketConfig, Message, WebSocket};
use zeroize::Zeroize;
const MODE: &str = "aead_xchacha20_poly1305_rtpsize";
const TICK: Duration = Duration::from_millis(20);
const KEEP: Duration = Duration::from_secs(5);
const LIMIT: usize = 1024 * 1024;

// poll(2) takes whole milliseconds. Rounding down makes each 20 ms audio
// deadline wake twice. While waiting for a peer there is no audio clock to
// service. The WebSocket still wakes immediately on a new control message.
fn wait_ms(audio: bool, until_frame: Duration, until_heartbeat: Duration, solo: Option<Duration>) -> i32 {
    let delay = if audio {
        until_frame.min(TICK)
    } else if let Some(keep) = solo {
        keep.min(Duration::from_secs(1))
    } else {
        Duration::from_millis(60)
    };
    delay.min(until_heartbeat).as_nanos().div_ceil(1_000_000) as i32
}

// Only the WebSocket and a stop request need to wake a bot alone in a room.
// A new participant arrives via the WebSocket before audio can start.
fn poll_socket(fd: i32, stop_fd: i32, ms: i32) -> i32 {
    let mut events = [
        libc::pollfd { fd, events: libc::POLLIN, revents: 0 },
        libc::pollfd { fd: stop_fd, events: libc::POLLIN, revents: 0 },
    ];
    let count = if stop_fd < 0 { 1 } else { 2 };
    unsafe { libc::poll(events.as_mut_ptr(), count, ms) }
}
#[test]
fn poll_deadlines() {
    let hb = Duration::from_secs(30);
    assert_eq!(wait_ms(true, Duration::from_micros(19_315), hb, None), 20);
    assert_eq!(wait_ms(true, Duration::ZERO, hb, None), 0);
    assert_eq!(wait_ms(false, Duration::ZERO, hb, None), 60);
    assert_eq!(wait_ms(false, TICK, Duration::from_micros(2333), None), 3);
    assert_eq!(wait_ms(true, TICK, Duration::from_millis(4), None), 4);
    assert_eq!(wait_ms(false, TICK, hb, Some(KEEP)), 1000);
    assert_eq!(wait_ms(false, TICK, hb, Some(Duration::from_millis(7))), 7);
    assert_eq!(wait_ms(false, TICK, Duration::from_millis(12), Some(KEEP)), 12);
    assert_eq!(wait_ms(true, TICK, hb, Some(KEEP)), 20);
}
#[test]
fn idle_poll_wakes_on_stop_or_gateway_data() {
    use std::os::unix::net::UnixStream;
    let ctrl = Controls::new();
    let stop = ctrl.stop_signal.as_ref().unwrap().0.as_raw_fd();
    let (mut rx, mut tx) = UnixStream::pair().unwrap();
    let fd = rx.as_raw_fd();
    assert_eq!(poll_socket(fd, stop, 0), 0);
    tx.write_all(b"x").unwrap();
    assert_eq!(poll_socket(fd, stop, 0), 1);
    rx.read_exact(&mut [0]).unwrap();
    assert_eq!(poll_socket(fd, stop, 0), 0);
    ctrl.stop();
    assert_ne!(ctrl.current() & STOP, 0);
    assert_eq!(poll_socket(fd, stop, 0), 1);
}
fn id(v: &V) -> Option<u64> {
    v.as_str()?.parse().ok().filter(|x| *x != 0)
}
fn u16n(v: &V) -> Result<u16> {
    v.as_u64()
        .and_then(|x| u16::try_from(x).ok())
        .ok_or("protocol")
}
fn u32n(v: &V) -> Result<u32> {
    v.as_u64()
        .and_then(|x| u32::try_from(x).ok())
        .ok_or("protocol")
}
#[cfg(feature = "microcord")]
fn allowed_ip(ip: IpAddr) -> bool {
    ip == std::net::Ipv4Addr::LOCALHOST
}
#[cfg(not(feature = "microcord"))]
fn allowed_ip(ip: IpAddr) -> bool {
    match ip {
        IpAddr::V4(v) => {
            !(v.is_private()
                || v.is_loopback()
                || v.is_link_local()
                || v.is_unspecified()
                || v.is_multicast()
                || v.is_broadcast()
                || v.octets()[0] == 0
                || v.octets()[0] >= 240
                || (v.octets()[0] == 100 && (64..128).contains(&v.octets()[1])))
        }
        IpAddr::V6(v) => v.segments()[0] & 0xe000 == 0x2000,
    }
}
pub fn call(request: V, ctrl: Arc<Controls>) -> Result<()> {
    let raw = request["endpoint"].as_str().ok_or("endpoint-missing")?;
    let ep = crate::endpoint::parse(raw)?;
    if ep.normalized {
        println!("endpoint-normalized");
    }
    println!("endpoint-ok");
    let mut addresses = (ep.host.as_str(), ep.port)
        .to_socket_addrs()
        .map_err(|_| "dns")?
        .peekable();
    addresses.peek().ok_or("dns")?;
    let mut public = addresses.filter(|a| allowed_ip(a.ip())).peekable();
    public.peek().ok_or("endpoint-address")?;
    println!("resolved");
    let addr = public
        .find_map(|a| TcpStream::connect_timeout(&a, Duration::from_secs(5)).ok())
        .ok_or("connect")?;
    addr.set_read_timeout(Some(Duration::from_secs(10)))
        .map_err(|_| "connect")?;
    addr.set_write_timeout(Some(Duration::from_secs(5)))
        .map_err(|_| "connect")?;
    let fd = addr.as_raw_fd();
    let config = WebSocketConfig::default()
        .max_message_size(Some(LIMIT))
        .max_frame_size(Some(LIMIT))
        .read_buffer_size(32768)
        .write_buffer_size(0)
        .max_write_buffer_size(2 * LIMIT);
    let (mut ws, _) = tungstenite::client_tls_with_config(
        ep.websocket_url(),
        addr,
        Some(config),
        None,
    )
    .map_err(|error| match error {
        tungstenite::HandshakeError::Failure(tungstenite::Error::Http(response))
            if matches!(response.status().as_u16(), 401 | 403) =>
        {
            "unauthorized"
        }
        tungstenite::HandshakeError::Failure(tungstenite::Error::Tls(_)) => "tls",
        tungstenite::HandshakeError::Failure(tungstenite::Error::Http(_)) => "upgrade",
        _ => "connect",
    })?;
    use tungstenite::stream::MaybeTlsStream;
    let stream = match ws.get_mut() {
        #[cfg(not(feature = "microcord"))]
        MaybeTlsStream::NativeTls(tls) => tls.get_mut(),
        #[cfg(feature = "microcord")]
        MaybeTlsStream::Plain(raw) => raw,
        _ => return Err("connect"),
    };
    stream.set_nonblocking(true).map_err(|_| "connect")?;
    println!("voice-ws");
    drive(ws, fd, request, ctrl, false)
}
#[cfg(feature = "microcord")]
fn lab_tone(samples: &crate::audio::Frame, expected: u32, own: u32) -> bool {
    let magnitude = |freq| {
        let w = std::f32::consts::TAU * freq as f32 / 48000.0;
        let (mut x, mut y) = (0f32, 0f32);
        for (i, sample) in samples.iter().enumerate() {
            let (s, c) = (i as f32 * w).sin_cos();
            x += *sample as f32 * s;
            y += *sample as f32 * c;
        }
        x.hypot(y) / samples.len() as f32
    };
    let level = magnitude(expected);
    level > 200.0 && level > 4.0 * magnitude(own)
}
#[cfg(all(test, feature = "microcord"))]
#[test]
fn probe_rejects_silence_and_own_tone() {
    let own = std::array::from_fn(|i| (4500.0 * (std::f32::consts::TAU * i as f32 / 80.0).sin()) as i16);
    assert!(!lab_tone(&[0; 960], 900, 600));
    assert!(!lab_tone(&own, 900, 600));
    assert!(lab_tone(&own, 600, 900));
    assert!(allowed_ip("127.0.0.1".parse().unwrap()));
    for host in ["127.0.0.2", "::1", "192.0.2.1", "10.0.0.1", "0.0.0.0"] {
        assert!(!allowed_ip(host.parse().unwrap()));
    }
}
fn close_reason(code: Option<u16>) -> &'static str {
    match code {
        Some(4003 | 4004 | 4006) => "unauthorized",
        Some(4014 | 4022) => "removed",
        _ => "connection",
    }
}
#[test]
fn voice_rejection_is_not_a_network_drop() {
    for code in [4003, 4004, 4006] {
        assert_eq!(close_reason(Some(code)), "unauthorized");
    }
    assert_eq!(close_reason(Some(4014)), "removed");
    assert_eq!(close_reason(None), "connection");
}
fn blocked(e: &tungstenite::Error) -> bool {
    matches!(e,tungstenite::Error::Io(io) if io.kind()==ErrorKind::WouldBlock)
}
fn send<S: Read + Write>(w: &mut WebSocket<S>, m: Message) -> Result<()> {
    match w.send(m) {
        Ok(()) => Ok(()),
        Err(e) if blocked(&e) => Ok(()),
        _ => Err("connection"),
    }
}
fn text<S: Read + Write>(w: &mut WebSocket<S>, op: u8, d: V) -> Result<()> {
    send(w, Message::text(json!({"op":op,"d":d}).to_string()))
}
fn package<S: Read + Write>(w: &mut WebSocket<S>, s: &mut davey::DaveSession) -> Result<()> {
    let mut bytes = vec![26];
    bytes.extend(s.create_key_package().map_err(|_| "encryption")?);
    send(w, Message::binary(bytes))
}
fn discover(addr: SocketAddr, ssrc: u32, local: bool) -> Result<(UdpSocket, String, u16)> {
    if addr.port() == 0 || (cfg!(feature = "microcord") && addr.port() < 1024) || (!allowed_ip(addr.ip()) && !(local && cfg!(test) && addr.ip().is_loopback()))
    {
        return Err("discovery");
    }
    let sock = UdpSocket::bind(if cfg!(feature = "microcord") {
        "127.0.0.1:0"
    } else if addr.is_ipv4() {
        "0.0.0.0:0"
    } else {
        "[::]:0"
    })
    .map_err(|_| "udp")?;
    sock.connect(addr).map_err(|_| "udp")?;
    sock.set_read_timeout(Some(Duration::from_millis(800)))
        .map_err(|_| "udp")?;
    let mut out = [0; 74];
    out[1] = 1;
    out[3] = 70;
    out[4..8].copy_from_slice(&ssrc.to_be_bytes());
    let mut incoming = [0; 128];
    for _ in 0..4 {
        sock.send(&out).map_err(|_| "udp")?;
        let end = Instant::now() + Duration::from_millis(800);
        while Instant::now() < end {
            let Ok(n) = sock.recv(&mut incoming) else {
                break;
            };
            if n != 74 || incoming[..4] != [0, 2, 0, 70] || incoming[4..8] != out[4..8] {
                continue;
            }
            let s = std::str::from_utf8(&incoming[8..72])
                .map_err(|_| "udp")?
                .split('\0')
                .next()
                .ok_or("udp")?;
            let ip: IpAddr = s.parse().map_err(|_| "udp")?;
            let port = u16::from_be_bytes([incoming[72], incoming[73]]);
            if port == 0 {
                continue;
            }
            sock.set_nonblocking(true).map_err(|_| "udp")?;
            return Ok((sock, ip.to_string(), port));
        }
    }
    Err("discovery")
}
fn ready<S: Read + Write>(w: &mut WebSocket<S>, transition: u16) -> Result<()> {
    if transition != 0 {
        text(w, 23, json!({"transition_id":transition}))?
    }
    Ok(())
}
pub(crate) fn drive<S: Read + Write>(
    mut ws: WebSocket<S>,
    fd: i32,
    mut req: V,
    ctrl: Arc<Controls>,
    local: bool,
) -> Result<()> {
    // The test build can use a private null sink. Normal local tests never open a device.
    #[cfg(feature = "microcord")]
    let probe = match req["probe"].as_u64() {
        Some(1) => Some((600, 900)),
        Some(2) => Some((900, 600)),
        _ => None,
    };
    #[cfg(feature = "microcord")]
    let mut heard = 0;
    #[cfg(feature = "microcord")]
    let use_devices = !local && probe.is_none();
    #[cfg(not(feature = "microcord"))]
    let use_devices = !local;
    #[cfg(test)]
    let use_devices = use_devices || req["virtual_audio"] == true;
    let user = id(&req["user"]).ok_or("setup")?;
    let channel = id(&req["channel"]).ok_or("setup")?;
    // This worker is only for guild voice allocations.
    let guild = id(&req["guild"]).ok_or("setup")?;
    if !req["peer"].is_null() {
        return Err("setup");
    }
    let mut members = vec![user];
    let policy = Policy::parse(&req["require_codes"])?;
    let mut allowed = crate::trust::roster(&req["roster"])?;
    if !allowed.contains(&user) {
        return Err("roster");
    }
    let mut check = crate::trust::Check::default();
    let mut mismatch_since = None;
    let mut group = crate::group::Group::new(user, channel)?;
    let mut ssrc = 0;
    let mut volumes = std::collections::HashMap::new();
    let mut streams: Vec<(u32, u64)> = Vec::new();
    let mut udp = None;
    let mut media: Option<Media> = None;
    let mut devices = Devices::default();
    devices.select(
        req["input"].as_str().unwrap_or_default().into(),
        req["output"].as_str().unwrap_or_default().into(),
    );
    let mut last_boot = crate::boot_ms();
    let mut last_ping = None;
    let mut local_talking = 0u8;
    let mut activity = Vec::with_capacity(13);
    let mut reported = Vec::with_capacity(13);
    let mut next_activity = Instant::now();
    let mut heartbeat = Duration::from_secs(15);
    let start = Instant::now();
    let mut next_hb = start + heartbeat;
    let mut next = start;
    let mut ack = true;
    let mut seq: i64 = -1;
    let mut greeted = false;
    let mut announced = false;
    let mut announced_securing = false;
    let mut security_generation = 0u64;
    let mut speaking = false;
    let mut silence = 0u8;
    let mut previous_mode = MUTED;
    let stop_fd = ctrl.stop_signal.as_ref().map(|(rx, _)| rx.as_raw_fd());
    let mut sent_keep = start;
    let mut keep_counter = 0u64;
    let mut input = [0u8; 4097];
    let mut initial_key = false;
    let (mut first_rx, mut first_tx) = (true, true);
    let mut mic_blocked = false;
    text(
        &mut ws,
        0,
        json!({"server_id":guild.to_string(),"user_id":user.to_string(),"session_id":req["session"],"token":req["ticket"],"max_dave_protocol_version":1,"video":false}),
    )?;
    req.take();
    loop {
        if ctrl.current() & STOP != 0 {
            let _ = ws.close(None);
            return Ok(());
        }
        let boot = crate::boot_ms();
        // Do not send samples captured before suspend after the machine wakes.
        if boot.saturating_sub(last_boot) > 5000 {
            return Err("connection");
        }
        last_boot = boot;
        if media.is_none() && start.elapsed() > Duration::from_secs(22) {
            return Err("timeout");
        }
        let write_pending = match ws.flush() {
            Ok(()) => false,
            Err(e) if blocked(&e) => true,
            Err(_) => return Err("connection"),
        };
        let mut changed = false;
        let mut proof = None;
        if let Some(changes) = ctrl.take() {
            if let Some(ids) = changes.roster {
                if !ids.contains(&user) {
                    return Err("roster");
                }
                allowed = ids;
                changed = true;
            }
            proof = changes.proof;
            if let Some((input, output)) = changes.routes {
                devices.select(input, output);
                mic_blocked = false;
            }
            for (uid, vol) in changes.volumes {
                if volumes.len() < 512 || volumes.contains_key(&uid) {
                    volumes.insert(uid, vol);
                }
            }
        }
        let mut exhausted = true;
        for _ in 0..48 {
            let msg = match ws.read() {
                Ok(v) => v,
                Err(e) if blocked(&e) => {
                    exhausted = false;
                    break;
                }
                Err(_) => return Err("connection"),
            };
            match msg {
                Message::Text(buf) => {
                    let event: V = serde_json::from_str(&buf).map_err(|_| "protocol")?;
                    if let Some(v) = event["seq"].as_i64() {
                        seq = v;
                    }
                    let d = &event["d"];
                    match event["op"].as_u64().ok_or("protocol")? {
                        8 => {
                            let ms = d["heartbeat_interval"].as_f64().ok_or("protocol")?;
                            if !(1000.0..=180000.0).contains(&ms) {
                                return Err("protocol");
                            }
                            heartbeat = Duration::from_millis((ms * 0.8) as u64);
                            next_hb = Instant::now();
                            if !greeted {
                                println!("voice-hello");
                            }
                            greeted = true;
                        }
                        6 => {
                            ack = true;
                            if let Some(t) = last_ping.take() {
                                println!(
                                    "ping {}",
                                    Instant::now()
                                        .saturating_duration_since(t)
                                        .as_millis()
                                        .min(180000)
                                );
                            }
                        }
                        2 => {
                            if udp.is_some()
                                || !d["modes"]
                                    .as_array()
                                    .is_some_and(|a| a.iter().any(|v| v == MODE))
                            {
                                return Err("protocol");
                            }
                            ssrc = u32n(&d["ssrc"])?;
                            let ip = d["ip"].as_str().ok_or("udp")?.parse().map_err(|_| "udp")?;
                            println!("udp-discovery");
                            let (sock, ip, port) =
                                discover(SocketAddr::new(ip, u16n(&d["port"])?), ssrc, local)?;
                            println!("udp-ready");
                            udp = Some(sock);
                            text(
                                &mut ws,
                                1,
                                json!({"protocol":"udp","data":{"address":ip,"port":port,"mode":MODE},
                               "codecs":[{"name":"opus","type":"audio","priority":1000,"payload_type":120}]}),
                            )?;
                        }
                        4 => {
                            if udp.is_none()
                                || media.is_some()
                                || d["mode"] != MODE
                                || d["dave_protocol_version"] != 1
                            {
                                return Err("encryption");
                            }
                            let bytes = d["secret_key"].as_array().ok_or("encryption")?;
                            if bytes.len() != 32 {
                                return Err("encryption");
                            }
                            let mut key = [0u8; 32];
                            for (n, v) in bytes.iter().enumerate() {
                                key[n] = u8::try_from(u32n(v)?).map_err(|_| "encryption")?;
                            }
                            let mut m = Media::new(ssrc, &key)?;
                            key.zeroize();
                            for (s, u) in &streams {
                                m.speaker(*s, *u)
                            }
                            media = Some(m);
                            if !initial_key {
                                package(&mut ws, &mut group.session)?;
                                initial_key = true
                            }
                            println!("transport");
                        }
                        5 | 11 | 12 => {
                            let mut ids = Vec::new();
                            if let Some(list) = d["user_ids"].as_array() {
                                ids.extend(list.iter().filter_map(id))
                            }
                            let uid = id(&d["user_id"]);
                            if let Some(u) = uid {
                                ids.push(u)
                            }
                            for u in ids {
                                if !members.contains(&u) {
                                    if members.len() >= 512 {
                                        return Err("capacity");
                                    }
                                    changed = true;
                                    members.push(u);
                                    println!("join {u}");
                                }
                            }
                            if let (Some(u), Some(s)) =
                                (uid, d["ssrc"].as_u64().or_else(|| d["audio_ssrc"].as_u64()))
                            {
                                if let Ok(s) = u32::try_from(s) {
                                    if s != 0 {
                                        if let Some(m) = media.as_mut() {
                                            m.speaker(s, u)
                                        } else if streams.len() < 512 {
                                            streams.push((s, u))
                                        }
                                    }
                                }
                            }
                        }
                        13 => {
                            if let Some(u) = id(&d["user_id"]) {
                                changed |= members.contains(&u);
                                members.retain(|v| *v != u);
                                streams.retain(|(_, v)| *v != u);
                                println!("left {u}");
                                if let Some(m) = media.as_mut() {
                                    m.forget(u)
                                }
                            }
                        }
                        21 => {
                            if d["protocol_version"] != 1 {
                                return Err("encryption");
                            }
                            let tr = u16n(&d["transition_id"])?;
                            changed = true;
                            group.prepare(tr)?;
                            ready(&mut ws, tr)?;
                        }
                        22 => {
                            let tr = u16n(&d["transition_id"])?;
                            group.execute(tr)?;
                        }
                        24 => {
                            if d["protocol_version"] != 1 {
                                return Err("encryption");
                            }
                            if d["epoch"] == 1 {
                                println!("group-reset");
                                changed = true;
                                group.reset()?;
                                package(&mut ws, &mut group.session)?;
                                initial_key = true;
                                // Pause devices before consuming another batch,
                                // even if a new Welcome is already buffered.
                                break;
                            }
                        }
                        _ => (),
                    }
                }
                Message::Binary(bytes) => {
                    if bytes.len() < 3 {
                        return Err("protocol");
                    }
                    seq = u16::from_be_bytes([bytes[0], bytes[1]]) as i64;
                    let data = &bytes[3..];
                    match bytes[2] {
                        25 => {
                            changed = true;
                            group.session.set_external_sender(data).map_err(|_| "encryption")?;
                        }
                        27 => {
                            // No local group exists until the external sender is known.
                            if group.session.group().is_none() {
                                continue;
                            }
                            changed = true;
                            if let Some(out) = media::proposals(&mut group.session, data, &allowed)
                                .map_err(|_| "proposals")?
                            {
                                send(&mut ws, Message::binary(out))?;
                            }
                        }
                        29 | 30 => {
                            if data.len() < 2 {
                                return Err("encryption");
                            }
                            let tr = u16::from_be_bytes([data[0], data[1]]);
                            changed = true;
                            match group.accept(bytes[2] == 30, tr, &data[2..], &allowed) {
                                Ok(true) => ready(&mut ws, tr)?,
                                Ok(false) => (),
                                Err(_) => {
                                    // Report the failed transition and offer a fresh
                                    // package on the same authenticated connection.
                                    group.reject(tr)?;
                                    println!("group-retry");
                                    text(&mut ws, 31, json!({"transition_id":tr}))?;
                                    package(&mut ws, &mut group.session)?;
                                    initial_key = true;
                                    break;
                                }
                            }
                        }
                        _ => (),
                    }
                }
                Message::Close(c) => {
                    let code = c.map(|f| u16::from(f.code));
                    if let Some(n @ 1000..=4999) = code {
                        println!("voice-close {n}");
                    }
                    return Err(close_reason(code));
                }
                _ => (),
            }
            // Pause before consuming an already-buffered Execute / Welcome.
            // A complete round trip within one batch must still revoke PTT.
            if check.active() && (changed || !group.is_secure(members.len())) {
                break;
            }
        }
        let now = Instant::now();
        if greeted && now >= next_hb {
            if !ack {
                return Err("connection");
            }
            let ms = SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap_or_default()
                .as_millis() as u64;
            text(&mut ws, 3, json!({"t":ms,"seq_ack":seq}))?;
            last_ping = Some(Instant::now());
            next_hb = now + heartbeat;
            ack = false;
        }
        let security_deadline = group.poll(now, members.len())?;
        if let (Some(sock), Some(m)) = (&udp, media.as_mut()) {
            for (uid, vol) in volumes.drain() {
                m.volume(uid, vol);
            }
            let encrypted = group.is_secure(members.len());
            // Any update in this batch revokes an old authorization, even
            // when the new group is immediately usable or the same size.
            if changed || !encrypted {
                if check.active() {
                    println!("waiting");
                }
                check.clear();
                ctrl.challenge.store(0, Ordering::SeqCst);
                ctrl.ready_generation.store(0, Ordering::SeqCst);
            } else if policy == Policy::RequireCodes && check.active() {
                if let Some(proof) = proof {
                    check.submit(&group.session, proof)?;
                }
            }
            // The status is available only for an intact, encrypted group
            // whose actual members exactly matched both Gateway rosters.
            let status = check.audio_status(policy);
            let secure = encrypted && status.is_some();
            let securing = !encrypted && security_deadline.is_some();
            if secure != announced || securing != announced_securing {
                announced = secure;
                announced_securing = securing;
                if secure {
                    security_generation = security_generation.checked_add(1).ok_or("protocol")?;
                    ctrl.ready_generation.store(security_generation, Ordering::SeqCst);
                    println!("{} {security_generation} {}", status.ok_or("protocol")?, check.privacy_code());
                } else {
                    ctrl.ready_generation.store(0, Ordering::SeqCst);
                    println!("{}", if securing { "securing" } else { "waiting" });
                    m.clear();
                    devices.close();
                    local_talking = 0;
                    reported.clear();
                    speaking = false;
                    silence = 0;
                }
            }
            if encrypted && !changed && !check.active() {
                let matched = check.begin(&group.session, &allowed, &members)?;
                if matched && policy == Policy::RequireCodes {
                    ctrl.challenge.store(check.serial(), Ordering::SeqCst);
                    check.request();
                }
            }
            if encrypted && !check.active() {
                let since = mismatch_since.get_or_insert(now);
                if now.duration_since(*since) > Duration::from_secs(15) {
                    return Err("roster");
                }
            } else {
                mismatch_since = None;
            }
            let mode = ctrl.current();
            if mode & STOP != 0 {
                return Ok(());
            }
            if sent_keep.elapsed() >= KEEP {
                let _ = sock.send(&keep_counter.to_be_bytes());
                keep_counter = keep_counter.wrapping_add(1);
                sent_keep = now;
            }
            for _ in 0..96 {
                match sock.recv(&mut input) {
                    Ok(n) if secure && mode & DEAF == 0 => {
                        if m.receive(&mut group.session, &input[..n]).is_some() && first_rx {
                            first_rx = false;
                            println!("first-rx");
                        }
                    }
                    Ok(_) => (),
                    Err(e) if e.kind() == ErrorKind::WouldBlock => break,
                    Err(_) => return Err("udp"),
                }
            }
            if now >= next && secure {
                if mode != previous_mode {
                    if mode & DEAF != 0 {
                        m.clear()
                    }
                    previous_mode = mode;
                    mic_blocked = false;
                }
                if use_devices {
                    match devices.set(mode == 0 && !mic_blocked, mode & DEAF == 0) {
                        Err("microphone") => {
                            println!("mic-failed");
                            mic_blocked = true;
                        }
                        Err("speakers") => {
                            ctrl.mode.fetch_or(MUTED | DEAF, Ordering::SeqCst);
                            devices.close();
                            mic_blocked = true;
                            println!("output-failed");
                        }
                        Err(reason) => return Err(reason),
                        Ok(()) => (),
                    }
                    if mode & DEAF == 0 {
                        devices.play(m.mix());
                    }
                }
                let frame = if use_devices && mode == 0 && !mic_blocked {
                    devices.capture()
                } else {
                    None
                };
                #[cfg(feature = "microcord")]
                let frame = if let Some((tx, rx)) = probe {
                    // Verify the peer's tone after transport, DAVE and Opus decoding.
                    // Each frequency spans a whole number of cycles per 20 ms frame.
                    let decoded = m.mix();
                    if mode & DEAF == 0 && heard < 20 && lab_tone(&decoded, rx, tx) {
                        heard += 1;
                        if heard == 20 {
                            println!("probe-ok");
                        }
                    }
                    (mode == 0).then(|| std::array::from_fn(|i| {
                        (4500.0 * (std::f32::consts::TAU * tx as f32 * i as f32 / 48000.0).sin()) as i16
                    }))
                } else {
                    frame
                };
                if frame.as_ref().is_some_and(|f| crate::audio::peak(f) > 450) {
                    local_talking = 13;
                } else if mode != 0 {
                    local_talking = 0;
                } else {
                    local_talking = local_talking.saturating_sub(1);
                }
                if now >= next_activity {
                    next_activity = now + Duration::from_millis(100);
                    activity.clear();
                    if local_talking != 0 {
                        activity.push(user);
                    }
                    m.active(&mut activity);
                    activity.sort_unstable();
                    activity.dedup();
                    if activity != reported {
                        let mut event = String::from("speaking");
                        for uid in &activity {
                            use std::fmt::Write;
                            let _ = write!(&mut event, " {uid}");
                        }
                        println!("{event}");
                        reported.clone_from(&activity);
                    }
                }
                if frame.is_some() {
                    if !speaking {
                        text(&mut ws, 5, json!({"speaking":1,"delay":0,"ssrc":ssrc}))?;
                        speaking = true;
                    }
                    silence = 5;
                }
                if frame.is_some() || silence > 0 {
                    let bytes = m.send(&mut group.session, frame.as_ref())?;
                    if frame.is_none() || ctrl.current() == 0 {
                        match sock.send(&bytes) {
                            Ok(n) if n == bytes.len() && frame.is_some() && first_tx => {
                                first_tx = false;
                                println!("first-tx");
                            }
                            Err(e) if e.kind() != ErrorKind::WouldBlock => return Err("udp"),
                            _ => (),
                        }
                    }
                    if frame.is_none() {
                        silence -= 1;
                    }
                }
                if speaking && silence == 0 {
                    text(&mut ws, 5, json!({"speaking":0,"delay":0,"ssrc":ssrc}))?;
                    speaking = false;
                }
                m.advance(1 + (now.duration_since(next).as_millis() / 20) as u32);
            }
        }
        if now >= next {
            next += TICK;
            if next <= now {
                next = now + TICK;
            }
        }
        if exhausted {
            continue;
        }
        let before_wait = Instant::now();
        // Keep the short poll during connection setup, group transitions or
        // backpressure, and as a fallback if the wake socket is unavailable.
        let solo = !write_pending && media.is_some() && members.len() < 2 && stop_fd.is_some();
        let ms = wait_ms(
            announced,
            next.saturating_duration_since(before_wait),
            if greeted {
                next_hb.saturating_duration_since(before_wait)
            } else {
                heartbeat
            },
            solo.then(|| KEEP.saturating_sub(sent_keep.elapsed())),
        );
        let ms = if let Some(end) = security_deadline {
            ms.min(end.saturating_duration_since(before_wait).as_nanos().div_ceil(1_000_000) as i32)
        } else {
            ms
        };
        if ms == 0 {
            continue;
        }
        poll_socket(fd, if solo { stop_fd.unwrap_or(-1) } else { -1 }, ms);
    }
}
