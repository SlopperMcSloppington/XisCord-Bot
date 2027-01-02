# Building XisCord-Bot

Use a recent Rust toolchain, a C++17 compiler and Qt 5.15. On Void Linux x86_64 with glibc, install the build dependencies and run these commands in the source directory.

```sh
sudo xbps-install -S base-devel pkg-config qt5-devel qt5-svg qt5-imageformats openssl-devel libsecret-devel glib-devel glib-networking libsoup3-devel pulseaudio-devel opus-devel rust cargo
make -j3 RELEASE=1
./build/bot/start-bot --check
./build/bot/start-bot
```

Keep the contents of `build/bot/` together. Cargo uses the checked-in lockfile and may need access to the registry. The portable archive also includes the Linux build dependencies as crate source archives in `source/crates.tar`.

Use the [setup guide](packaging/START-HERE.txt) for permissions, audio devices, encrypted tokens and diagnostics.

## Emoji data

The build uses a checked-in table. To regenerate it, save [Unicode Emoji 15.1 test data](https://www.unicode.org/Public/emoji/15.1/emoji-test.txt) as `emoji-test.txt` and run

```sh
python3 tools/generate_emoji.py emoji-test.txt > native/emoji_names.inc
```

## Tests

Run `make check-native` with a C++17 compiler to check request validation and background polling without Qt or Rust. For the full suite, install the build dependencies above and run

```sh
make -j3 RELEASE=1 test
make RELEASE=1 check-audio
```

The Qt tests use local HTTP replies, a WebSocket fixture and simulated voice events. They check bot identity, saved tokens, offline preview, chat, channel switching, microphone controls, reconnects, state file permissions and bounded GIF playback. The storage tests also cover incorrect passphrases, damaged records and keyring failures.

The Rust tests exercise encrypted voice and DAVE participant verification locally. The additional audio test needs PulseAudio and pactl. It routes a tone through a private virtual device to test two-way audio, mute, push-to-talk and rejoining in both automatic and participant-code modes. No test needs a Discord account.

## Offline benchmarks

Run `make -j3 RELEASE=1 benchmark` to measure the desktop client with synthetic data. The test reports the median of seven timed batches after warm-up. The voice fixture has 32 rooms, a 16-person call and an open participant list. Search checks repeated misses across 150 loaded messages. The append test delivers bursts of 40 messages to the same page.

The reaction test alternates one count on a message with eight reactions. The attachment test selects a 4 MiB file and verifies its sealed snapshot and SHA-256 digest.

Times include synchronous UI work and scheduled voice list refreshes. They exclude display painting between batches, network latency and audio processing. The RSS reading covers only the offline desktop process after the append test. Compare builds on the same machine with the same flags.
