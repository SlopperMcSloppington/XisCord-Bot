#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Keep this test off the desktop audio server. Start only an isolated null sink.
set -eu
cd "$(dirname "$0")/.."
umask 077
work=$(mktemp -d)
cleanup() {
    for p in "${ui:-}" "${media:-}" "${pulse:-}"; do
        if test -n "$p"; then kill "$p" 2>/dev/null || true; wait "$p" 2>/dev/null || true; fi
    done
    rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
port=$((42000 + $$ % 18000))
export PULSE_SERVER="tcp:127.0.0.1:$port" PULSE_COOKIE="$work/cookie" PULSE_RUNTIME_PATH="$work"
export PULSE_SOURCE=xc_test.monitor PULSE_SINK=xc_test
head -c 256 /dev/urandom > "$PULSE_COOKIE"
pulseaudio -n --daemonize=no --exit-idle-time=-1 --use-pid-file=no \
    --load="module-native-protocol-tcp listen=127.0.0.1 port=$port auth-cookie=$PULSE_COOKIE" \
    --load="module-null-sink sink_name=xc_test rate=48000 channels=1" --log-level=0 >/dev/null 2>&1 &
pulse=$!
i=0
until pactl info >/dev/null 2>&1; do
    i=$((i+1))
    if test "$i" -gt 30; then echo "Could not start private audio server" >&2; exit 1; fi
    sleep 0.1
done
kill -0 "$pulse"
test "$(pactl list sources short|cut -f2)" = xc_test.monitor
test "$(pactl list sinks short|cut -f2)" = xc_test
printf '%s\n' '{"input":"xc_test.monitor"}' | timeout 20s ./build/bot/xiscord-bot-audio --mic-test >"$work/levels"
awk 'NF!=2 || $1!="level" || $2!~/^[0-9]+$/ || $2>100 {bad=1} END {exit (bad || NR!=100)}' "$work/levels"
echo "Verified 100 mic level samples from the isolated monitor"
testbin=$(cd voice/rust && "${CARGO:-cargo}" test --release --locked --no-run --message-format=json | sed -n 's/.*"executable":"\([^"]*\/xiscord_audio-[^"]*\)".*/\1/p' | tail -1)
test -x "$testbin"
"$testbin" --exact tests::virtual_voice_round_trip --ignored --nocapture
