#!/usr/bin/env bash
# Runs inside a distribution container under dbus-run-session + xvfb-run:
# starts the MOCKED NetworkManager D-Bus service, starts the release binary
# from the mounted path, and requires --version, --status and --scan to work.
set -euo pipefail

WHYFY_BIN="${1:?usage: $0 <whyfy-binary> <repo-root>}"
REPO="${2:?usage: $0 <whyfy-binary> <repo-root>}"
VERSION="$(tr -d '\r\n' < "$REPO/VERSION")"
HERE="$REPO/native/linux/tests"

say() { printf '%s\n' "$*"; }
fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }
[ -x "$WHYFY_BIN" ] || fail "binary not executable: $WHYFY_BIN"
[ -n "${DISPLAY:-}" ] || fail "DISPLAY is not set"
[ -n "${DBUS_SESSION_BUS_ADDRESS:-}" ] || fail "session bus is not set"
for tool in python3 dbus-daemon timeout; do
    command -v "$tool" >/dev/null 2>&1 || fail "missing tool in container: $tool"
done

WORK="$(mktemp -d /tmp/whyfy-distro-XXXXXX)"
APP_PID=""
MOCK_PID=""
SYS_DBUS_PID=""
cleanup() {
    if [ -n "$APP_PID" ] && kill -0 "$APP_PID" 2>/dev/null; then
        kill "$APP_PID" 2>/dev/null || true
        wait "$APP_PID" 2>/dev/null || true
    fi
    if [ -n "$MOCK_PID" ] && kill -0 "$MOCK_PID" 2>/dev/null; then
        kill "$MOCK_PID" 2>/dev/null || true
        wait "$MOCK_PID" 2>/dev/null || true
    fi
    if [ -n "$SYS_DBUS_PID" ] && kill -0 "$SYS_DBUS_PID" 2>/dev/null; then
        kill "$SYS_DBUS_PID" 2>/dev/null || true
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

export HOME="$WORK/home"
export XDG_CONFIG_HOME="$HOME/.config"
export XDG_STATE_HOME="$HOME/.local/state"
export XDG_RUNTIME_DIR="$WORK/run"
export XDG_CACHE_HOME="$WORK/cache"
mkdir -p "$XDG_CONFIG_HOME/whyfy" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR" "$XDG_CACHE_HOME"
chmod 700 "$XDG_RUNTIME_DIR"
cat > "$XDG_CONFIG_HOME/whyfy/config.json" <<'JSON'
{"whitelist":["whyfy-test-b"],"scan_interval":"1s","confirm_scans":1}
JSON

dbus-daemon --session --fork --print-address=1 --print-pid=1 > "$WORK/dbus.info"
export DBUS_SYSTEM_BUS_ADDRESS="$(sed -n '1p' "$WORK/dbus.info")"
SYS_DBUS_PID="$(sed -n '2p' "$WORK/dbus.info")"
[ -n "$DBUS_SYSTEM_BUS_ADDRESS" ] && [ -n "$SYS_DBUS_PID" ] || fail "private system bus did not start"

export WF_MOCK_OFF_FILE="$WORK/wifi-off"
export WF_MOCK_READY="$WORK/mock.ready"
export WF_MOCK_DELAY_FILE="$WORK/delay"
export WF_MOCK_SCAN_CONTROL="$WORK/scan"
export WF_MOCK_ACTIVATION_LOG="$WORK/activations.log"
export WF_MOCK_ACTIVATE_DELAY_FILE="$WORK/actdelay"
export WF_MOCK_BAD_DETAILS_FILE="$WORK/bad"
export WF_MOCK_HW_PROP_FILE="$WORK/hw"
: > "$WF_MOCK_DELAY_FILE"
echo immediate > "$WF_MOCK_SCAN_CONTROL"
: > "$WF_MOCK_ACTIVATION_LOG"
echo 0 > "$WF_MOCK_ACTIVATE_DELAY_FILE"
python3 "$HERE/nm_mock.py" > "$WORK/mock.log" 2>&1 &
MOCK_PID=$!
for _ in $(seq 1 120); do
    [ -f "$WF_MOCK_READY" ] && break
    if ! kill -0 "$MOCK_PID" 2>/dev/null; then
        cat "$WORK/mock.log" >&2
        fail "NetworkManager mock exited"
    fi
    sleep 0.1
done
[ -f "$WF_MOCK_READY" ] || { cat "$WORK/mock.log" >&2; fail "NetworkManager mock did not start"; }

out="$("$WHYFY_BIN" --version 2>&1)" || fail "--version failed: $out"
[ "$out" = "whyfy ${VERSION} (Blood)" ] || fail "unexpected --version: $out"
say "DISTRO_VERSION_OK $out"

"$WHYFY_BIN" > "$WORK/app.out" 2>&1 &
APP_PID=$!
STATUS="$XDG_STATE_HOME/whyfy/status.txt"
ready=0
for _ in $(seq 1 400); do
    if ! kill -0 "$APP_PID" 2>/dev/null; then
        cat "$WORK/app.out" >&2 || true
        fail "app exited before writing status"
    fi
    if [ -f "$STATUS" ] && grep -q '^ssid: whyfy-test-b$' "$STATUS"; then
        ready=1
        break
    fi
    sleep 0.1
done
[ "$ready" -eq 1 ] || { [ -f "$STATUS" ] && cat "$STATUS" >&2 || true; cat "$WORK/app.out" >&2 || true; fail "app did not connect to whyfy-test-b (mock)"; }

timeout 5 "$WHYFY_BIN" --status > "$WORK/status.out"
grep -qF 'permission: authorized' "$WORK/status.out" || fail "--status missing permission"
grep -qF 'power: on' "$WORK/status.out" || fail "--status missing power"
grep -qF 'ssid: whyfy-test-b' "$WORK/status.out" || fail "--status missing ssid"
grep -qF 'auto switch: on' "$WORK/status.out" || fail "--status missing auto switch"
say "DISTRO_STATUS_OK"

timeout 25 "$WHYFY_BIN" --scan > "$WORK/scan.out"
grep -qF 'whyfy-test-a' "$WORK/scan.out" || fail "--scan missing whyfy-test-a"
grep -qF 'whyfy-test-b' "$WORK/scan.out" || fail "--scan missing whyfy-test-b"
grep -Eq '[0-9]+ dBm' "$WORK/scan.out" || fail "--scan missing dBm"
say "DISTRO_SCAN_OK"

say "DISTRO_APP_OK version=status=scan"
