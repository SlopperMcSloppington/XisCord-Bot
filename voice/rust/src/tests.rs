// SPDX-License-Identifier: GPL-3.0-only
//! Local peers only. Real DAVE sessions, Opus frames and encrypted UDP packets.
use super::*;
use davey::{DaveSession, ProposalsOperationType};
use openmls::prelude::{tls_codec::Serialize, *};
use openmls_basic_credential::SignatureKeyPair;
use openmls_rust_crypto::OpenMlsRustCrypto;
use serde_json::json;
use std::{
    net::{TcpListener, TcpStream, UdpSocket},
    os::fd::AsRawFd,
    time::Duration,
};
use tungstenite::{Message, WebSocket};

fn add_proposal(package: &[u8], signer: &SignatureKeyPair) -> Vec<u8> {
    let kp = KeyPackageIn::tls_deserialize_exact_bytes(package)
        .unwrap()
        .validate(
            OpenMlsRustCrypto::default().crypto(),
            ProtocolVersion::Mls10,
        )
        .unwrap();
    let proposal = ExternalProposal::new_add::<OpenMlsRustCrypto>(
        kp,
        GroupId::from_slice(&42u64.to_be_bytes()),
        GroupEpoch::from(0),
        signer,
        SenderExtensionIndex::new(0),
    )
    .unwrap();
    VLBytes::new(proposal.tls_serialize_detached().unwrap())
        .tls_serialize_detached()
        .unwrap()
}

fn setup() -> (DaveSession, DaveSession) {
    let mut a = media::session(21, 42).unwrap();
    let mut b = media::session(22, 42).unwrap();
    let signer = SignatureKeyPair::new(
        Ciphersuite::MLS_128_DHKEMP256_AES128GCM_SHA256_P256.signature_algorithm(),
    )
    .unwrap();
    let authority = ExternalSender::new(
        signer.public().into(),
        BasicCredential::new(vec![0, 1, 1, 0]).into(),
    )
    .tls_serialize_detached()
    .unwrap();
    for side in [&mut a, &mut b] {
        side.set_external_sender(&authority).unwrap();
    }
    let encoded = add_proposal(&b.create_key_package().unwrap(), &signer);
    let members = &[21, 22];
    let update = a
        .process_proposals(ProposalsOperationType::APPEND, &encoded, Some(members))
        .unwrap()
        .unwrap();
    assert!(media::transition(&mut a, false, 7, &update.commit, members).unwrap());
    assert!(media::transition(&mut b, true, 7, &update.welcome.unwrap(), members).unwrap());
    for s in [&mut a, &mut b] {
        assert!(s.execute_transition(7).unwrap());
        assert!(s.can_encrypt());
    }
    assert_eq!(a.voice_privacy_code(), b.voice_privacy_code());
    (a, b)
}
#[test]
fn audio_controls_expire_and_coalesce() {
    let c = Controls::new();
    assert_eq!(c.current(), MUTED);
    c.ready_generation.store(1, Ordering::SeqCst);
    assert!(c.command("hold 1"));
    assert_eq!(c.current(), 0);
    c.hold_until.store(boot_ms(), Ordering::SeqCst);
    assert_eq!(c.current(), MUTED);
    assert!(c.command("talk 1"));
    assert!(c.command(r#"{"input":"a","output":"b"}"#));
    assert_eq!(c.current(), MUTED);
    assert!(c.command(r#"{"user":"14","volume":0}"#));
    assert!(c.command(r#"{"user":"14","volume":200}"#));
    assert!(!c.command(r#"{"user":"14","volume":201}"#));
    assert!(!c.command(r#"{"input":"a\u0000b","output":""}"#));
    assert!(!c.command("invalid"));
    let next = c.take().unwrap();
    assert_eq!(next.routes, Some(("a".into(), "b".into())));
    assert_eq!(next.volumes.get(&14), Some(&200));
    assert!(c.take().is_none());
    assert!(c.command("deaf"));
    assert_eq!(c.current(), DEAF | MUTED);
    assert_eq!(audio::peak(&[i16::MIN; 960]), 32768);
}
#[test]
fn rekey_mute_rejects_stale_hold() {
    let c = Controls::new();
    assert!(c.command("talk 0"));
    assert_eq!(c.current(), MUTED);
    c.ready_generation.store(1, Ordering::SeqCst);
    assert!(c.command("hold 1"));
    assert_eq!(c.current(), 0);
    c.ready_generation.store(0, Ordering::SeqCst);
    assert!(c.command("hold 1") && c.command("talk 2"));
    assert_eq!(c.current(), MUTED);
    c.ready_generation.store(2, Ordering::SeqCst);
    assert_eq!(c.current(), MUTED);
    assert!(c.command("hold 1") && c.command("talk 1"));
    // Finish an old command that was already past the generation check.
    c.requested_generation.store(1, Ordering::SeqCst);
    c.mode.store(HOLD, Ordering::SeqCst);
    assert_eq!(c.current(), MUTED);
    assert!(c.command("hold 2"));
    assert_eq!(c.current(), 0);
    assert!(c.command("muted"));
    assert_eq!(c.current(), MUTED);
}

#[test]
fn roster_change_revokes_an_in_flight_unmute() {
    let ctrl = Controls::new();
    ctrl.ready_generation.store(1, Ordering::SeqCst);
    assert!(ctrl.command("talk 1"));
    assert_eq!(ctrl.current(), 0);
    assert!(ctrl.command(r#"{"roster":["21","23"]}"#));
    ctrl.ready_generation.store(1, Ordering::SeqCst);
    assert_eq!(ctrl.current(), MUTED);
    assert!(ctrl.take().unwrap().roster.is_some());
    assert_eq!(ctrl.current(), MUTED);
}

#[test]
fn independent_peer_check_requires_exact_members_and_current_codes() {
    let (a,b) = setup();
    assert!(trust::roster(&json!(["21","21"])).is_err());
    assert!(trust::roster(&json!(["21","0"])).is_err());
    let mut check = trust::Check::default();
    let both = &[21,22];
    assert!(!check.begin(&a, &[21], both).unwrap());
    assert!(!check.begin(&a, both, &[21,23]).unwrap());
    assert!(!check.begin(&a, both, &[21,22,23]).unwrap());
    assert!(!check.verified());
    assert!(check.begin(&a, both, both).unwrap());
    let digits = b.get_verification_code(21).unwrap();
    let serial = check.serial();
    let proof = |serial, peer, digits| trust::Proof {serial, peer, digits};
    check.submit(&a, proof(serial,23,digits.clone())).unwrap();
    check.submit(&a, proof(serial,22,"0".repeat(45))).unwrap();
    assert!(!check.verified());
    check.submit(&a, proof(serial,22,digits.clone())).unwrap();
    assert!(check.verified());
    assert_eq!(check.audio_status(trust::Policy::RequireCodes), Some("verified"));
    check.clear();
    assert!(!check.verified());
    assert!(check.begin(&a, both, both).unwrap());
    check.submit(&a, proof(serial,22,digits)).unwrap();
    assert!(!check.verified());
}
#[test]
fn reject_proposal_outside_main_gateway_roster() {
    let signer = SignatureKeyPair::new(
        Ciphersuite::MLS_128_DHKEMP256_AES128GCM_SHA256_P256.signature_algorithm(),
    ).unwrap();
    let authority = ExternalSender::new(
        signer.public().into(), BasicCredential::new(vec![1,2]).into(),
    ).tls_serialize_detached().unwrap();
    let mut local = media::session(21,42).unwrap();
    let mut peer = media::session(22,42).unwrap();
    local.set_external_sender(&authority).unwrap();
    peer.set_external_sender(&authority).unwrap();
    let mut payload = vec![0];
    payload.extend(add_proposal(&peer.create_key_package().unwrap(), &signer));
    assert!(media::proposals(&mut local,&payload,&[21,23]).is_err());
}
#[test]
fn automatic_calls_require_matching_encrypted_members_and_never_claim_verification() {
    use trust::Policy::{self, Automatic, RequireCodes};
    assert_eq!(Policy::parse(&json!(false)).unwrap(), Automatic);
    assert_eq!(Policy::parse(&json!(true)).unwrap(), RequireCodes);
    assert!(Policy::parse(&Value::Null).is_err());
    assert!(Policy::parse(&json!("false")).is_err());
    let (a, b) = setup();
    let both = &[21, 22];
    let mut check = trust::Check::default();
    assert!(check.audio_status(Automatic).is_none());
    assert!(!check.begin(&a, &[21], both).unwrap());
    assert!(check.audio_status(Automatic).is_none());
    assert!(!check.begin(&a, both, &[21, 21]).unwrap());
    assert!(!check.begin(&a, both, &[21, 23]).unwrap());
    assert!(check.audio_status(Automatic).is_none());
    assert!(check.begin(&a, both, &[22, 21]).unwrap());
    assert_eq!(check.audio_status(Automatic), Some("encrypted"));
    assert_eq!(Some(check.privacy_code()), b.voice_privacy_code());
    assert!(!check.verified() && check.audio_status(RequireCodes).is_none());
    check.clear();
    assert!(check.audio_status(Automatic).is_none() && check.privacy_code().is_empty());
}
fn authorize(ctrl: &Controls, peer: &DaveSession, generation: u64, require_codes: bool) {
    if !require_codes {
        // The desktop has yet to send its unmute command. No challenge or
        // synthetic proof is needed to obtain encrypted readiness.
        wait_for_generation(ctrl, generation);
        assert_eq!(ctrl.challenge.load(Ordering::SeqCst), 0);
        assert_eq!(ctrl.current(), MUTED);
        return;
    }
    for _ in 0..1500 {
        if ctrl.challenge.load(Ordering::SeqCst) == generation {
            break;
        }
        thread::sleep(Duration::from_millis(2));
    }
    assert_eq!(ctrl.challenge.load(Ordering::SeqCst),generation);
    assert_eq!(ctrl.ready_generation.load(Ordering::SeqCst),0);
    assert!(ctrl.command(&format!("talk {generation}")));
    assert_eq!(ctrl.current(), MUTED);
    // Obtain the independent participant's code from their real DAVE session.
    let code = peer.get_verification_code(21).unwrap();
    assert!(ctrl.command(&json!({"serial":generation.to_string(),"peer":"22","verify":code}).to_string()));
    wait_for_generation(ctrl,generation);
    assert_eq!(ctrl.current(), MUTED);
}
fn wait_for_generation(ctrl: &Controls, expected: u64) {
    for _ in 0..1500 {
        if ctrl.ready_generation.load(Ordering::SeqCst) == expected {
            return;
        }
        thread::sleep(Duration::from_millis(2));
    }
    assert_eq!(ctrl.ready_generation.load(Ordering::SeqCst), expected);
}
#[test]
fn two_way_local_encrypted_voice() {
    let (mut a, mut b) = setup();
    let mut left = media::Media::new(123, &[4; 32]).unwrap();
    let mut right = media::Media::new(456, &[5; 32]).unwrap();
    let mut left_rx = media::Media::new(123, &[5; 32]).unwrap();
    let mut right_rx = media::Media::new(456, &[4; 32]).unwrap();
    left_rx.speaker(456, 22);
    right_rx.speaker(123, 21);
    let x = UdpSocket::bind("127.0.0.1:0").unwrap();
    let y = UdpSocket::bind("127.0.0.1:0").unwrap();
    x.connect(y.local_addr().unwrap()).unwrap();
    y.connect(x.local_addr().unwrap()).unwrap();
    for s in [&x, &y] {
        s.set_read_timeout(Some(Duration::from_secs(1))).unwrap();
    }
    let mut buf = [0; 2048];
    let mut count = 0;
    for tick in 0..180 {
        if tick == 150 {
            left_rx.volume(22, 0);
        }
        if tick == 160 {
            left_rx.volume(22, 200);
        }
        if tick == 170 {
            left_rx.volume(22, 100);
        }
        let samples =
            std::array::from_fn(|i| (((i + tick * 960) as f32 * 0.083).sin() * 12000.) as i16);
        let tx = left.send(&mut a, Some(&samples)).unwrap();
        let ty = right.send(&mut b, Some(&samples)).unwrap();
        x.send(&tx).unwrap();
        y.send(&ty).unwrap();
        let n = x.recv(&mut buf).unwrap();
        left_rx.receive(&mut a, &buf[..n]).unwrap();
        let n = y.recv(&mut buf).unwrap();
        right_rx.receive(&mut b, &buf[..n]).unwrap();
        let one = left_rx.mix();
        let two = right_rx.mix();
        if tick >= 150 {
            let mut active = vec![];
            left_rx.active(&mut active);
            assert_eq!(active, vec![22]);
            let peak = audio::peak(&one);
            assert!(audio::peak(&two) > 5000);
            match tick {
                150..160 => assert_eq!(peak, 0),
                160..170 => assert!(peak > 16000),
                _ => assert!((5000..16000).contains(&peak)),
            }
        } else if one.iter().any(|v| v.unsigned_abs() > 200)
            && two.iter().any(|v| v.unsigned_abs() > 200)
        {
            count += 1;
        }
        left.advance(1);
        right.advance(1);
    }
    assert!(count > 140);
    left_rx.clear();
    assert_eq!(left_rx.mix(), [0; 960]);
}
#[test]
fn no_frames_before_encryption() {
    let mut d = media::session(2, 3).unwrap();
    let mut m = media::Media::new(1, &[1; 32]).unwrap();
    assert!(m.send(&mut d, Some(&[0; 960])).is_err());
}
#[test]
fn allow_only_voice_hosts() {
    #[cfg(not(feature = "microcord"))]
    assert!(crate::endpoint::parse("rotterdam123.discord.media:443").is_ok());
    #[cfg(feature = "microcord")]
    {
        assert!(crate::endpoint::parse("127.0.0.1:23456").is_ok());
        for x in ["127.0.0.1:80", "127.0.0.2:23456", "localhost:23456",
            "127.0.0.1:23456/", "rotterdam123.discord.media:443", "127.0.0.1:65536"] {
            assert!(crate::endpoint::parse(x).is_err());
        }
    }
    for x in [
        "127.0.0.1",
        "discord.media.example",
        "bad@x.discord.media",
        "other.net:443",
        "x.discord.media/path",
        "x.discord.media:0",
    ] {
        assert!(crate::endpoint::parse(x).is_err())
    }
}
#[test]
fn local_voice_handshake() {
    with_gateway(false, false)
}
#[test]
fn local_voice_handshake_with_member_codes() {
    with_gateway(false, true)
}

#[test]
#[ignore = "Requires an isolated PulseAudio server with only the xc_test null sink and monitor"]
fn virtual_voice_round_trip() {
    assert_eq!(std::env::var("PULSE_SOURCE").unwrap(), "xc_test.monitor");
    assert_eq!(std::env::var("PULSE_SINK").unwrap(), "xc_test");
    assert!(std::env::var("PULSE_SERVER")
        .unwrap()
        .starts_with("tcp:127.0.0.1:"));
    with_gateway(true, false);
    with_gateway(true, true);
}
fn with_gateway(virtual_audio: bool, require_codes: bool) {
    let srv = TcpListener::bind("127.0.0.1:0").unwrap();
    let address = srv.local_addr().unwrap();
    let udp = UdpSocket::bind("127.0.0.1:0").unwrap();
    udp.set_read_timeout(Some(Duration::from_secs(3))).unwrap();
    let ctrl = Arc::new(Controls::new());
    let flag = ctrl.clone();
    let client = thread::spawn(move || {
        let tcp = TcpStream::connect(address).unwrap();
        let fd = tcp.as_raw_fd();
        let (mut ws, _) = tungstenite::client("ws://localhost/", tcp).unwrap();
        ws.get_mut().set_nonblocking(true).unwrap();
        wire::drive(
            ws,
            fd,
            json!({"user":"21","channel":"42","guild":"77","ticket":"fixture","session":"local","roster":["21","22"],"require_codes":require_codes,"virtual_audio":virtual_audio}),
            flag,
            true,
        )
    });
    let tcp = srv.accept().unwrap().0;
    tcp.set_read_timeout(Some(Duration::from_secs(3))).unwrap();
    let mut ws = tungstenite::accept(tcp).unwrap();
    fn next(ws: &mut WebSocket<TcpStream>) -> Value {
        loop {
            let m = ws.read().unwrap();
            let e: Value = serde_json::from_str(m.to_text().unwrap()).unwrap();
            if e["op"] != 3 {
                return e;
            }
        }
    }
    let ident = next(&mut ws);
    assert_eq!(ident["op"], 0);
    assert_eq!(ident["d"]["server_id"], "77");
    assert_eq!(ident["d"]["user_id"], "21");
    assert_eq!(ident["d"]["token"], "fixture");
    assert_eq!(ident["d"]["max_dave_protocol_version"], 1);
    let mode = "aead_xchacha20_poly1305_rtpsize";
    for e in [
        json!({"op":8,"d":{"heartbeat_interval":45000}}),
        json!({"op":2,"d":{"ssrc":123,"ip":"127.0.0.1","port":udp.local_addr().unwrap().port(),"modes":[mode]}}),
    ] {
        ws.send(Message::text(e.to_string())).unwrap()
    }
    let mut buf = [0; 74];
    let (n, addr) = udp.recv_from(&mut buf).unwrap();
    assert_eq!(n, 74);
    assert_eq!(buf[1], 1);
    buf[1] = 2;
    buf[8..17].copy_from_slice(b"127.0.0.1");
    buf[72..].copy_from_slice(&addr.port().to_be_bytes());
    udp.send_to(&buf, addr).unwrap();
    let select = next(&mut ws);
    assert_eq!(select["op"], 1);
    assert_eq!(select["d"]["data"]["port"], addr.port());
    ws.send(Message::text(
        json!({"op":4,"d":{"mode":mode,"dave_protocol_version":1,"secret_key":vec![1u8;32]}})
            .to_string(),
    ))
    .unwrap();
    fn package(ws: &mut WebSocket<TcpStream>) -> Vec<u8> {
        loop {
            match ws.read().unwrap() {
                Message::Binary(payload) => {
                    assert_eq!(payload[0], 26);
                    return payload.to_vec();
                }
                Message::Text(t) if serde_json::from_str::<Value>(&t).unwrap()["op"] == 3 => (),
                _ => panic!("expected a fresh key package"),
            }
        }
    }
    // Emulate another participant using a real pending group, the voice
    // server's external sender and the latest key package from the client.
    fn invite(package: &[u8], signer: &SignatureKeyPair, authority: &[u8], tr: u16)
        -> (DaveSession, Vec<u8>)
    {
        let mut other = media::session(22, 42).unwrap();
        other.set_external_sender(authority).unwrap();
        let data = add_proposal(&package[1..], signer);
        let members = &[21, 22];
        let update = other
            .process_proposals(ProposalsOperationType::APPEND, &data, Some(members))
            .unwrap()
            .unwrap();
        assert!(media::transition(&mut other, false, tr, &update.commit, members).unwrap());
        assert!(other.execute_transition(tr).unwrap());
        (other, update.welcome.unwrap())
    }
    fn event(ws: &mut WebSocket<TcpStream>, event: Value) {
        ws.send(Message::text(event.to_string())).unwrap();
    }
    fn welcome(ws: &mut WebSocket<TcpStream>, bytes: &[u8], tr: u8) {
        ws.send(Message::binary([&[0, tr, 30, 0, tr][..], bytes].concat())).unwrap();
        let ready = next(ws);
        assert_eq!(ready["op"], 23, "a valid welcome triggered a group error");
        assert_eq!(ready["d"]["transition_id"], tr);
        event(ws, json!({"op":22,"d":{"transition_id":tr}}));
    }
    // A pong confirms the worker consumed all preceding WebSocket events.
    fn sync(ws: &mut WebSocket<TcpStream>) {
        ws.send(Message::Ping(vec![42].into())).unwrap();
        loop {
            match ws.read().unwrap() {
                Message::Pong(_) => break,
                Message::Text(t) if serde_json::from_str::<Value>(&t).unwrap()["op"] == 3 => (),
                _ => panic!("unexpected message before pong"),
            }
        }
    }
    let first = package(&mut ws);
    let signer = SignatureKeyPair::new(
        Ciphersuite::MLS_128_DHKEMP256_AES128GCM_SHA256_P256.signature_algorithm(),
    )
    .unwrap();
    let authority = ExternalSender::new(
        signer.public().into(),
        BasicCredential::new(vec![1, 2, 3, 4]).into(),
    )
    .tls_serialize_detached()
    .unwrap();
    event(&mut ws, json!({"op":11,"d":{"user_ids":["22"]}}));
    ws.send(Message::binary([&[0, 1, 25][..], &authority].concat())).unwrap();
    let (first_peer, first_welcome) = invite(&first, &signer, &authority, 7);
    welcome(&mut ws, &first_welcome, 7);
    sync(&mut ws);
    authorize(&ctrl, &first_peer, 1, require_codes);
    assert!(ctrl.command("hold 1"));
    // One person leaves the bot alone and later comes back. The same
    // voice socket stays open. The server does not send a second opcode 25.
    event(&mut ws, json!({"op":13,"d":{"user_id":"22"}}));
    event(&mut ws, json!({"op":24,"d":{"protocol_version":1,"epoch":1}}));
    event(&mut ws, json!({"op":21,"d":{"protocol_version":1,"transition_id":0}}));
    let second = package(&mut ws);
    assert_ne!(first, second);
    wait_for_generation(&ctrl, 0);
    sync(&mut ws);
    event(&mut ws, json!({"op":11,"d":{"user_ids":["22"]}}));
    let (mut other, second_welcome) = invite(&second, &signer, &authority, 8);
    welcome(&mut ws, &second_welcome, 8);
    sync(&mut ws);
    authorize(&ctrl, &other, 2, require_codes);
    assert!(ctrl.command("hold 1"));
    assert_eq!(ctrl.current(), MUTED);

    // A rejected group should elicit opcode 31 then a fresh 26 on this
    // same socket. Neither the rejected transition nor its late Execute
    // is allowed to activate audio.
    if !virtual_audio {
        let mut last = second;
        for (seq, op) in [(9u8, 29u8), (11, 30)] {
            let generation = ctrl.ready_generation.load(Ordering::SeqCst);
            assert!(ctrl.command(&format!("talk {generation}")));
            ws.send(Message::binary(vec![0, seq, op, 0, seq, 0])).unwrap();
            let rejected = next(&mut ws);
            assert_eq!(rejected["op"], 31);
            assert_eq!(rejected["d"]["transition_id"], seq);
            let fresh = package(&mut ws);
            assert_ne!(fresh, last);
            event(&mut ws, json!({"op":22,"d":{"transition_id":seq}}));
            sync(&mut ws);
            assert_eq!(ctrl.current(), MUTED);
            let (new_peer, new_welcome) = invite(&fresh, &signer, &authority, (seq+1) as u16);
            welcome(&mut ws, &new_welcome, seq+1);
            sync(&mut ws);
            authorize(&ctrl, &new_peer, generation+1, require_codes);
            assert_eq!(ctrl.current(), MUTED);
            last = fresh;
        }
    }
    // Also test the other ordering. After a second solo reset the bot
    // receives an add proposal and its own commit wins, instead of receiving
    // a Welcome from the returning participant.
    if !virtual_audio {
        event(&mut ws, json!({"op":13,"d":{"user_id":"22"}}));
        event(&mut ws, json!({"op":24,"d":{"protocol_version":1,"epoch":1}}));
        event(&mut ws, json!({"op":21,"d":{"protocol_version":1,"transition_id":0}}));
        let _fresh = package(&mut ws);
        sync(&mut ws);
        let mut peer = media::session(22, 42).unwrap();
        peer.set_external_sender(&authority).unwrap();
        let add = add_proposal(&peer.create_key_package().unwrap(), &signer);
        event(&mut ws, json!({"op":11,"d":{"user_ids":["22"]}}));
        ws.send(Message::binary([&[0, 13, 27, 0][..], &add].concat())).unwrap();
        let Message::Binary(reply) = ws.read().unwrap() else {
            panic!("expected a commit and welcome");
        };
        assert_eq!(reply[0], 28);
        let (_, welcome_data) = MlsMessageIn::tls_deserialize_bytes(&reply[1..]).unwrap();
        let commit = &reply[1..reply.len()-welcome_data.len()];
        assert!(media::transition(&mut peer, true, 14, welcome_data, &[21, 22]).unwrap());
        ws.send(Message::binary([&[0, 14, 29, 0, 14][..], commit].concat())).unwrap();
        let confirm = next(&mut ws);
        assert_eq!(confirm["op"], 23);
        assert_eq!(confirm["d"]["transition_id"], 14);
        event(&mut ws, json!({"op":22,"d":{"transition_id":14}}));
        assert!(peer.execute_transition(14).unwrap());
        sync(&mut ws);
        assert!(peer.can_encrypt());
    }
    if virtual_audio {
        event(&mut ws, json!({"op":5,"d":{"user_id":"22","ssrc":456,"speaking":1}}));
        let mut peer = media::Media::new(456, &[1; 32]).unwrap();
        peer.fixture_sender();
        peer.speaker(123, 21);
        udp.set_nonblocking(true).unwrap();
        let mut rx = [0u8; 2048];
        let start = std::time::Instant::now();
        let (mut open_heard, mut held_heard) = (0, 0);
        for i in 0..210 {
            if i == 5 {
                assert!(ctrl.command(r#"{"input":"xc_test.monitor","output":"xc_test"}"#));
            }
            if i == 15 {
                // Same command as an unmuted manual join on voice-ready.
                assert!(ctrl.command("talk 2"));
            }
            if i == 90 {
                assert!(ctrl.command("muted"));
            }
            if (115..180).contains(&i) && i % 10 == 5 {
                assert!(ctrl.command("hold 2"));
            }
            if i == 180 {
                ctrl.mode.store(DEAF | MUTED, Ordering::SeqCst);
            }
            let samples =
                std::array::from_fn(|j| (((i * 960 + j) as f32 * 0.083).sin() * 12000.) as i16);
            let bytes = peer.send(&mut other, Some(&samples)).unwrap();
            udp.send_to(&bytes, addr).unwrap();
            peer.advance(1);
            while let Ok((n, src)) = udp.recv_from(&mut rx) {
                assert_eq!(src, addr);
                if n <= 8 {
                    continue;
                }
                assert!(
                    (15..105).contains(&i) || (115..195).contains(&i),
                    "unexpected transmission at frame {i}"
                );
                peer.receive(&mut other, &rx[..n]).unwrap();
            }
            if peer.mix().iter().any(|x| x.unsigned_abs() > 200) {
                if i < 115 { open_heard += 1 } else { held_heard += 1 }
            }
            thread::sleep(
                (start + Duration::from_millis(20 * (i + 1) as u64))
                    .saturating_duration_since(std::time::Instant::now()),
            );
        }
        println!("Audible frames after rejoin (require_codes={require_codes}): {open_heard} open mic, {held_heard} push-to-talk");
        assert!(open_heard > 5 && held_heard > 5 && open_heard + held_heard > 30);
    }
    ctrl.stop();
    assert!(client.join().unwrap().is_ok());
}
