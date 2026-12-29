// SPDX-License-Identifier: GPL-3.0-only
//! Validate the Gateway allocation once. DNS, TLS and the WebSocket upgrade
//! all use the same authority. No part of the original URL is logged.
use crate::Result;

pub(crate) struct Endpoint {
    pub host: String,
    pub port: u16,
    pub normalized: bool,
}

impl Endpoint {
    pub fn websocket_url(&self) -> String {
        let scheme = if cfg!(feature = "microcord") { "ws" } else { "wss" };
        format!("{scheme}://{}:{}/?v=8", self.host, self.port)
    }
}

#[cfg(feature = "microcord")]
pub(crate) fn parse(raw: &str) -> Result<Endpoint> {
    let port = raw.strip_prefix("127.0.0.1:")
        .and_then(|p| p.parse::<u16>().ok())
        .filter(|p| *p >= 1024 && raw == format!("127.0.0.1:{p}"))
        .ok_or("endpoint")?;
    Ok(Endpoint { host: "127.0.0.1".into(), port, normalized: false })
}

// A full WSS URL may already have a version/JSON query. Never copy it
// to the socket. This worker only implements the v8 JSON protocol.
#[cfg(not(feature = "microcord"))]
fn check_query(query: &str) -> Result<()> {
    if query.is_empty() {
        return Ok(());
    }
    let (mut version, mut encoding) = (false, false);
    for item in query.split('&') {
        match item.split_once('=') {
            Some(("v", v)) if !version && !v.is_empty() && v.len() <= 3
                && v.bytes().all(|b| b.is_ascii_digit()) => version = true,
            Some(("encoding", "json")) if !encoding => encoding = true,
            _ => return Err("endpoint-query"),
        }
    }
    Ok(())
}

#[cfg(not(feature = "microcord"))]
pub(crate) fn parse(raw: &str) -> Result<Endpoint> {
    let s = raw.trim_matches([' ', '\t']);
    if s.is_empty() {
        return Err("endpoint-missing");
    }
    if raw.len() > 1024 || !s.bytes().all(|b| b.is_ascii_graphic())
        || s.contains(['@', '#', '\\', '%']) {
        return Err("endpoint-syntax");
    }
    let s = if let Some((scheme, rest)) = s.split_once("://") {
        if !scheme.eq_ignore_ascii_case("wss") {
            return Err("endpoint-scheme");
        }
        rest
    } else {
        s.strip_prefix("//").unwrap_or(s)
    };
    let authority = match s.split_once('?') {
        Some((base, query)) => {
            check_query(query)?;
            base
        }
        None => s,
    };
    let authority = authority.strip_suffix('/').unwrap_or(authority);
    if authority.contains('/') {
        return Err("endpoint-path");
    }
    let (name, port) = if let Some((host, port)) = authority.split_once(':') {
        if port.is_empty() || port.len() > 5 || !port.bytes().all(|b| b.is_ascii_digit()) {
            return Err("endpoint-port");
        }
        (host, port.parse::<u16>().ok().filter(|n| *n != 0).ok_or("endpoint-port")?)
    } else {
        (authority, 443)
    };
    let host = name.strip_suffix('.').unwrap_or(name).to_ascii_lowercase();
    if host.len() > 253 || host.split('.').any(|label| {
        label.is_empty() || label.len() > 63
            || label.starts_with('-') || label.ends_with('-')
            || !label.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-')
    }) {
        return Err("endpoint-host");
    }
    if ![".discord.media", ".discord.gg", ".discord.com"]
        .iter().any(|suffix| host.ends_with(suffix)) {
        return Err("endpoint-domain");
    }
    let normalized = raw != host && raw != format!("{host}:{port}");
    Ok(Endpoint {host, port, normalized})
}

// Included in the shipped worker so --check exercises the production parser
// without a bot token, resolution, socket or media device.
#[cfg(not(feature = "microcord"))]
pub(crate) fn self_check() -> bool {
    let expected = "wss://fixture.discord.media:2083/?v=8";
    ["fixture.discord.media:2083", "fixture.discord.media:2083/",
     "wss://fixture.discord.media:2083/", "WSS://Fixture.Discord.Media.:2083/?v=8&encoding=json"]
        .iter().all(|raw| parse(raw).is_ok_and(|ep| ep.websocket_url() == expected))
        && ["127.0.0.1:2083", "wss://fixture.discord.media.example/",
            "ws://fixture.discord.media", "example.org@fixture.discord.media"]
            .iter().all(|raw| parse(raw).is_err())
}

#[cfg(feature = "microcord")]
pub(crate) fn self_check() -> bool {
    parse("127.0.0.1:2083").is_ok() && parse("fixture.discord.media:2083").is_err()
}

#[cfg(all(test, not(feature = "microcord")))]
mod tests {
    use super::*;

    #[test]
    fn normalizes_authority_once() {
        assert!(self_check());
        for (raw, host, port, changed) in [
            ("sweetwater-12345.discord.media:2048", "sweetwater-12345.discord.media", 2048, false),
            ("voice.discord.gg", "voice.discord.gg", 443, false),
            ("//Voice.Discord.COM./", "voice.discord.com", 443, true),
            ("wss://c-ams01-a1b2c3d4.discord.media:2083/", "c-ams01-a1b2c3d4.discord.media", 2083, true),
            ("  wSs://EU.Discord.Media:443/?encoding=json&v=8\t", "eu.discord.media", 443, true),
            ("x.discord.media:4555?v=8", "x.discord.media", 4555, true),
            ("x.discord.media:443/", "x.discord.media", 443, true),
            ("x.discord.media:65535?", "x.discord.media", 65535, true),
            ("x.discord.media/?v=4", "x.discord.media", 443, true),
        ] {
            let ep = parse(raw).unwrap();
            assert_eq!(ep.host, host);
            assert_eq!(ep.port, port);
            assert_eq!(ep.normalized, changed);
            assert_eq!(ep.websocket_url(), format!("wss://{host}:{port}/?v=8"));
        }
    }

    #[test]
    fn disallows_untrusted_or_ambiguous_allocations() {
        for (raw, reason) in [
            ("", "missing"),
            (" \t", "missing"),
            ("wss://", "host"),
            ("ws://x.discord.media", "scheme"),
            ("https://x.discord.media", "scheme"),
            ("wss://x.discord.media.example/", "domain"),
            ("discord.media", "domain"),
            ("notdiscord.media", "domain"),
            ("wss://127.0.0.1:443", "domain"),
            ("wss://localhost", "domain"),
            ("192.168.1.1:443", "domain"),
            ("a.-x.discord.media", "host"),
            ("a-.discord.media", "host"),
            ("a..discord.media", "host"),
            ("x.discord.media..", "host"),
            ("wss://user:pass@x.discord.media", "syntax"),
            ("x.discord.media@foo.invalid", "syntax"),
            ("x.discord.media#y", "syntax"),
            ("x.discord.media/%2f", "syntax"),
            ("x.discord.media\\evil", "syntax"),
            ("x.discord.media\r\n", "syntax"),
            ("a\0.discord.media", "syntax"),
            ("a。discord.media", "syntax"),
            ("x.discord.media:0", "port"),
            ("x.discord.media:65536", "port"),
            ("x.discord.media:+443", "port"),
            ("x.discord.media:", "port"),
            ("x.discord.media:443:80", "port"),
            ("x.discord.media//", "path"),
            ("x.discord.media/a", "path"),
            ("x.discord.media/?token=anything", "query"),
            ("x.discord.media?v=8&v=7", "query"),
            ("x.discord.media/?encoding=etf", "query"),
        ] {
            assert_eq!(parse(raw).err(), Some(format!("endpoint-{reason}").as_str()), "{raw:?}");
        }
        assert!(parse(&format!("{}.discord.media", "x".repeat(64))).is_err());
        assert!(parse(&format!("{}discord.media", "xyz.".repeat(61))).is_err());
        assert!(parse(&" ".repeat(1025)).is_err());
    }
}
