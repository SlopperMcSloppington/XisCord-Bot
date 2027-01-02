# XisCord-Bot credits

XisCord 3.0.5-dm.3 builds on the XisCord Linux 2.0 bot client (Bot 4). The XisCord contributors updated the sign-in screen, channel list, voice controls and local preview on 29 December 2026.

## Original project, references and voice libraries

| Project | Contribution to XisCord |
| --- | --- |
| [Discord Lite](https://github.com/dosdude1/discord-lite) by Collin Mistr (dosdude1) | Original Mac client, interface design and PNG artwork reused in the Linux port. |
| [Dissent](https://github.com/diamondburned/dissent) | Inspiration for Quick Switch and a reference for live message handling. |
| [Abaddon](https://github.com/uowuo/abaddon) | C++ reference for connecting to voice channels and managing call state. |
| [Serein](https://github.com/ViceVerse-cz/Serein) | Reference for Gateway and server voice sessions. |
| [Microcord server](https://github.com/microcord/server/tree/54b3e04911da5e87f202f033e71b0af2daaca2a7) | Test server for the earlier XisCord voice lab. The separate lab bundle includes its source and AGPL terms. |
| [Sunbird](https://github.com/sunbird-tools/sunbird) | Reference for selecting the pinned Microcord test backend. |
| [PostgreSQL](https://www.postgresql.org/) | Database for the earlier Microcord test environment. |
| [davey](https://github.com/Snazzah/davey) | Rust library used by the voice worker for Discord’s DAVE encryption protocol. |
| [OpenMLS](https://github.com/openmls/openmls) | Messaging Layer Security implementation used by davey and the local voice tests. |
| [libdave](https://github.com/discord/libdave) and [Discord API docs](https://github.com/discord/discord-api-docs) | Protocol and design references for voice and chat. |

The Linux port is based on [Discord Lite at revision 815d344](https://github.com/dosdude1/discord-lite/tree/815d344b180a48aefb593c944b1a2af81838f8f0). XisCord reimplements the interface in Qt and adds Linux desktop integration and a Rust voice worker.

The voice design draws on [Abaddon at 7b3a4ff](https://github.com/uowuo/abaddon/tree/7b3a4ff97ae6490a15adaa0a792ea9225c4c9e51) and [Serein at 49d46e8](https://github.com/ViceVerse-cz/Serein/tree/49d46e8b75dc1b8215475f0681282be6d93cd41a). XisCord uses davey for DAVE. The other Discord clients are design references, with no endorsement implied.

Earlier versions also referenced [Serein at 6f75359](https://github.com/ViceVerse-cz/Serein/tree/6f7535996d86b9ff13fe80b6831593fafbb3d96f) for login changes and DM recipient handling, the [community Gateway reference](https://docs.discord.food/gateway/using-gateway) for optional capabilities, and [Discord’s status codes](https://docs.discord.com/developers/topics/opcodes-and-status-codes) for connection errors.

## Emoji names

The message renderer uses a modified table of [Unicode Emoji 15.1 names](https://www.unicode.org/Public/emoji/15.1/emoji-test.txt) © 2023 Unicode, Inc. It combines presentation variants and uses shorter names for common emoji. See Unicode License v3 in [THIRD-PARTY.txt](THIRD-PARTY.txt), entry 96.

## Notification and voice channel sounds

[Brad Turcotte (Brad Sucks)](https://actsofvolition.com/2004/11/newsoundsfor/) created these sounds for Gaim in 2004. XisCord includes three unmodified WAV files from [Pidgin](https://pidgin.im/) via the [Pidgin source mirror](https://github.com/Intika-Pidgin/Pidgin/tree/master/share/sounds).

| Original file | When XisCord plays it |
| --- | --- |
| `receive.wav` | A message notification arrives |
| `login.wav` | You join a server voice channel |
| `logout.wav` | You leave a server voice channel |

These files retain [Pidgin’s GNU GPL version 2 licence](https://marc.info/?l=pidgin-support&m=124293086922529&w=2). The original `COPYING`, `COPYRIGHT` and `AUTHORS` files accompany them in `sounds/pidgin/`.

## Linux libraries and desktop tools

| Area | Projects |
| --- | --- |
| Interface and images | [Qt Base](https://github.com/qt/qtbase), [Qt SVG](https://github.com/qt/qtsvg), [Qt Image Formats](https://github.com/qt/qtimageformats) and [Noto Emoji](https://github.com/googlefonts/noto-emoji) |
| Networking and system services | [GLib and GIO](https://github.com/GNOME/glib), [libsoup](https://github.com/GNOME/libsoup), [OpenSSL](https://github.com/openssl/openssl) and [libsecret](https://github.com/GNOME/libsecret) |
| Voice audio | [Opus](https://github.com/xiph/opus), [PulseAudio](https://gitlab.freedesktop.org/pulseaudio/pulseaudio) and the PulseAudio compatibility service from [PipeWire](https://gitlab.freedesktop.org/pipewire/pipewire) |
| Desktop notifications and playback | [libnotify](https://github.com/GNOME/libnotify), [mpg123](https://www.mpg123.de/download.shtml) and [FFmpeg](https://github.com/FFmpeg/FFmpeg) |

## Licence and assets

The XisCord contributors distribute the application code under the **GNU General Public License, version 3 only** (`GPL-3.0-only`). See [LICENSE](LICENSE) for the full copyleft terms.

Third-party software and assets retain their respective licences. Discord and its marks belong to their respective owners. XisCord is an independent project. The XisCord logo and Qt interface are carried forward from the Linux client.

## Rust repositories

The locked Linux x86_64 build and tests use 153 Rust packages from 79 repositories. [THIRD-PARTY.txt](THIRD-PARTY.txt) includes licence notices and source links. The desktop archive also includes the corresponding crate sources.

| Repository | Crates and versions |
| --- | --- |
| [Amanieu/parking_lot](https://github.com/Amanieu/parking_lot) | `lock_api 0.4.14`, `parking_lot 0.11.2`, `parking_lot_core 0.8.6` |
| [bitflags/bitflags](https://github.com/bitflags/bitflags) | `bitflags 2.13.2` |
| [bluss/scopeguard](https://github.com/bluss/scopeguard) | `scopeguard 1.2.0` |
| [BurntSushi/memchr](https://github.com/BurntSushi/memchr) | `memchr 2.8.4` |
| [comex/rust-shlex](https://github.com/comex/rust-shlex) | `shlex 2.0.1` |
| [crossbeam-rs/crossbeam](https://github.com/crossbeam-rs/crossbeam) | `crossbeam-deque 0.8.8`, `crossbeam-epoch 0.9.21`, `crossbeam-utils 0.8.23` |
| [cryptocorrosion/cryptocorrosion](https://github.com/cryptocorrosion/cryptocorrosion) | `ppv-lite86 0.2.21` |
| [cryspen/hpke-rs](https://github.com/cryspen/hpke-rs) | `hpke-rs 0.6.1`, `hpke-rs-crypto 0.6.1`, `hpke-rs-rust-crypto 0.6.1` |
| [cryspen/libcrux](https://github.com/cryspen/libcrux) | `libcrux-intrinsics 0.0.6`, `libcrux-platform 0.0.3`, `libcrux-secrets 0.0.5`, `libcrux-sha3 0.0.8`, `libcrux-traits 0.0.6` |
| [cuviper/autocfg](https://github.com/cuviper/autocfg) | `autocfg 1.5.2` |
| [dalek-cryptography/curve25519-dalek](https://github.com/dalek-cryptography/curve25519-dalek) | `curve25519-dalek 4.1.3`, `curve25519-dalek-derive 0.1.1`, `ed25519-dalek 2.2.0`, `x25519-dalek 2.0.1` |
| [dalek-cryptography/subtle](https://github.com/dalek-cryptography/subtle) | `subtle 2.6.1` |
| [djc/rustc-version-rs](https://github.com/djc/rustc-version-rs) | `rustc_version 0.4.1` |
| [dtolnay/itoa](https://github.com/dtolnay/itoa) | `itoa 1.0.19` |
| [dtolnay/proc-macro2](https://github.com/dtolnay/proc-macro2) | `proc-macro2 1.0.112` |
| [dtolnay/quote](https://github.com/dtolnay/quote) | `quote 1.0.47` |
| [dtolnay/semver](https://github.com/dtolnay/semver) | `semver 1.0.28` |
| [dtolnay/syn](https://github.com/dtolnay/syn) | `syn 2.0.119`, `syn 3.0.10` |
| [dtolnay/thiserror](https://github.com/dtolnay/thiserror) | `thiserror 2.0.24`, `thiserror-impl 2.0.24` |
| [dtolnay/unicode-ident](https://github.com/dtolnay/unicode-ident) | `unicode-ident 1.0.27` |
| [dtolnay/zmij](https://github.com/dtolnay/zmij) | `zmij 1.0.23` |
| [fizyk20/generic-array](https://github.com/fizyk20/generic-array) | `generic-array 0.14.7` |
| [google/zerocopy](https://github.com/google/zerocopy) | `zerocopy 0.8.66` |
| [hacspec/hax](https://github.com/hacspec/hax) | `hax-lib 0.3.6`, `hax-lib-macros 0.3.6` |
| [hyperium/http](https://github.com/hyperium/http) | `http 1.6.0` |
| [ia0/data-encoding](https://github.com/ia0/data-encoding) | `data-encoding 2.11.1` |
| [mcgoo/vcpkg-rs](https://github.com/mcgoo/vcpkg-rs) | `vcpkg 0.2.15` |
| [openmls/openmls](https://github.com/openmls/openmls) | `openmls 0.8.3`, `openmls_basic_credential 0.5.0`, `openmls_memory_storage 0.5.0`, `openmls_rust_crypto 0.5.1`, `openmls_traits 0.5.0` |
| [paholg/typenum](https://github.com/paholg/typenum) | `typenum 1.20.1` |
| [rayon-rs/either](https://github.com/rayon-rs/either) | `either 1.19.0` |
| [rayon-rs/rayon](https://github.com/rayon-rs/rayon) | `rayon 1.12.0`, `rayon-core 1.13.0` |
| [rust-lang/cc-rs](https://github.com/rust-lang/cc-rs) | `cc 1.16.0`, `find-msvc-tools 0.1.18` |
| [rust-lang/cfg-if](https://github.com/rust-lang/cfg-if) | `cfg-if 1.0.5` |
| [rust-lang/futures-rs](https://github.com/rust-lang/futures-rs) | `futures 0.3.34`, `futures-channel 0.3.34`, `futures-core 0.3.34`, `futures-executor 0.3.34`, `futures-io 0.3.34`, `futures-macro 0.3.34`, `futures-sink 0.3.34`, `futures-task 0.3.34`, `futures-util 0.3.34` |
| [rust-lang/libc](https://github.com/rust-lang/libc) | `libc 0.2.192` |
| [rust-lang/log](https://github.com/rust-lang/log) | `log 0.4.35` |
| [rust-lang/pin-utils](https://github.com/rust-lang/pin-utils) | `pin-utils 0.1.1` |
| [rust-lang/pkg-config-rs](https://github.com/rust-lang/pkg-config-rs) | `pkg-config 0.3.34` |
| [rust-native-tls/rust-native-tls](https://github.com/rust-native-tls/rust-native-tls) | `native-tls 0.2.18` |
| [rust-num/num-derive](https://github.com/rust-num/num-derive) | `num-derive 0.4.2` |
| [rust-num/num-traits](https://github.com/rust-num/num-traits) | `num-traits 0.2.19` |
| [rust-openssl/rust-openssl](https://github.com/rust-openssl/rust-openssl) | `openssl 0.10.83`, `openssl-macros 0.1.2`, `openssl-sys 0.9.119` |
| [rust-random/getrandom](https://github.com/rust-random/getrandom) | `getrandom 0.2.17`, `getrandom 0.3.4` |
| [rust-random/rand](https://github.com/rust-random/rand) | `rand 0.8.8`, `rand 0.9.5`, `rand_chacha 0.3.1`, `rand_chacha 0.9.0`, `rand_core 0.6.4`, `rand_core 0.9.5` |
| [rust-random/rand_core](https://github.com/rust-random/rand_core) | `rand_core 0.10.1` |
| [RustCrypto/AEADs](https://github.com/RustCrypto/AEADs) | `aes-gcm 0.10.3`, `chacha20poly1305 0.10.1` |
| [RustCrypto/block-ciphers](https://github.com/RustCrypto/block-ciphers) | `aes 0.8.4` |
| [RustCrypto/block-modes](https://github.com/RustCrypto/block-modes) | `ctr 0.9.2` |
| [RustCrypto/crypto-bigint](https://github.com/RustCrypto/crypto-bigint) | `crypto-bigint 0.5.5` |
| [RustCrypto/elliptic-curves](https://github.com/RustCrypto/elliptic-curves) | `k256 0.13.4`, `p256 0.13.2`, `p384 0.13.1`, `primeorder 0.13.6` |
| [RustCrypto/formats](https://github.com/RustCrypto/formats) | `base16ct 0.2.0`, `base64ct 1.8.3`, `const-oid 0.9.6`, `der 0.7.10`, `pem-rfc7468 0.7.0`, `pkcs8 0.10.2`, `sec1 0.7.3`, `spki 0.7.3`, `tls_codec 0.4.2`, `tls_codec_derive 0.4.2` |
| [RustCrypto/hashes](https://github.com/RustCrypto/hashes) | `sha1 0.10.7`, `sha2 0.10.9` |
| [RustCrypto/KDFs](https://github.com/RustCrypto/KDFs) | `hkdf 0.12.4` |
| [RustCrypto/MACs](https://github.com/RustCrypto/MACs) | `hmac 0.12.1` |
| [RustCrypto/password-hashes](https://github.com/RustCrypto/password-hashes) | `pbkdf2 0.12.2`, `scrypt 0.11.0` |
| [RustCrypto/signatures](https://github.com/RustCrypto/signatures) | `ecdsa 0.16.9`, `ed25519 2.2.3`, `rfc6979 0.4.0` |
| [RustCrypto/stream-ciphers](https://github.com/RustCrypto/stream-ciphers) | `chacha20 0.9.1`, `salsa20 0.10.2` |
| [RustCrypto/traits](https://github.com/RustCrypto/traits) | `aead 0.5.2`, `cipher 0.4.4`, `crypto-common 0.1.7`, `digest 0.10.7`, `elliptic-curve 0.13.8`, `signature 2.2.0`, `universal-hash 0.5.1` |
| [RustCrypto/universal-hashes](https://github.com/RustCrypto/universal-hashes) | `ghash 0.5.1`, `poly1305 0.8.0`, `polyval 0.6.2` |
| [RustCrypto/utils](https://github.com/RustCrypto/utils) | `block-buffer 0.10.4`, `cpufeatures 0.2.17`, `inout 0.1.4`, `opaque-debug 0.3.1`, `zeroize 1.9.2`, `zeroize_derive 1.5.0` |
| [rustls/openssl-probe](https://github.com/rustls/openssl-probe) | `openssl-probe 0.2.2` |
| [seanmonstar/httparse](https://github.com/seanmonstar/httparse) | `httparse 1.10.1` |
| [sebcrozet/instant](https://github.com/sebcrozet/instant) | `instant 0.1.13` |
| [serde-rs/bytes](https://github.com/serde-rs/bytes) | `serde_bytes 0.11.19` |
| [serde-rs/json](https://github.com/serde-rs/json) | `serde_json 1.0.157` |
| [serde-rs/serde](https://github.com/serde-rs/serde) | `serde 1.0.230`, `serde_core 1.0.230`, `serde_derive 1.0.230` |
| [SergioBenitez/version_check](https://github.com/SergioBenitez/version_check) | `version_check 0.9.5` |
| [sfackler/foreign-types](https://github.com/sfackler/foreign-types) | `foreign-types 0.3.2`, `foreign-types-shared 0.1.1` |
| [SimonSapin/rust-utf8](https://github.com/SimonSapin/rust-utf8) | `utf-8 0.7.6` |
| [smallvec/smallvec](https://github.com/smallvec/smallvec) | `smallvec 1.16.7` |
| [snapview/tungstenite-rs](https://github.com/snapview/tungstenite-rs) | `tungstenite 0.28.0` |
| [Snazzah/davey](https://github.com/Snazzah/davey) | `davey 0.2.1` |
| [taiki-e/pin-project-lite](https://github.com/taiki-e/pin-project-lite) | `pin-project-lite 0.2.19` |
| [tokio-rs/bytes](https://github.com/tokio-rs/bytes) | `bytes 1.12.2` |
| [tokio-rs/slab](https://github.com/tokio-rs/slab) | `slab 0.4.12` |
| [tokio-rs/tracing](https://github.com/tokio-rs/tracing) | `tracing 0.1.45`, `tracing-attributes 0.1.32`, `tracing-core 0.1.37` |
| [tomaka/wasm-timer](https://github.com/tomaka/wasm-timer) | `fluvio-wasm-timer 0.2.5` |
| [zkcrypto/ff](https://github.com/zkcrypto/ff) | `ff 0.13.1` |
| [zkcrypto/group](https://github.com/zkcrypto/group) | `group 0.13.0` |
