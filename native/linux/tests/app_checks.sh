#!/usr/bin/env bash
# Exercises the full Whyfy binary against a running backend: CLI login item,
# automatic switching to a stronger saved network, single instance, logs,
# --status and --scan, and the public probe's current-network read.
set -euo pipefail

WHYFY_BIN=$1
PROBE_BIN=$2
WORK_DIR=$3
INITIAL_SSID=$4
TARGET_SSID=$5

BASE="$WORK_DIR/app"
rm -rf "$BASE"
mkdir -p "$BASE/config/whyfy" "$BASE/state" "$BASE/run" "$BASE/home"
chmod 700 "$BASE/run"

export XDG_CONFIG_HOME="$BASE/config"
export XDG_STATE_HOME="$BASE/state"
export XDG_RUNTIME_DIR="$BASE/run"
export HOME="$BASE/home"

STATUS="$XDG_STATE_HOME/whyfy/status.txt"
LOG="$XDG_STATE_HOME/whyfy/logs/whyfy.log"

on_error() {
    local rc=$?
    local line=$1
    local cmd=$2
    echo "app_checks failed at line ${line} (rc=${rc}): ${cmd}" >&2
    if [ -f "$STATUS" ]; then
        echo "--- status" >&2
        cat "$STATUS" >&2
    fi
    if [ -f "$LOG" ]; then
        echo "--- log" >&2
        tail -80 "$LOG" >&2
    fi
    if [ -f "$BASE/app.out" ]; then
        echo "--- app stdout/stderr" >&2
        cat "$BASE/app.out" >&2
    fi
    if command -v nmcli >/dev/null 2>&1; then
        echo "--- nmcli device status" >&2
        nmcli -t device status 2>&1 || true
        echo "--- NetworkManager journal" >&2
        journalctl -u NetworkManager --no-pager -n 120 2>&1 || true
    fi
    if [ -f "$WORK_DIR/hostapd-a.log" ]; then
        echo "--- hostapd-a.log" >&2
        tail -40 "$WORK_DIR/hostapd-a.log" >&2
    fi
    if [ -f "$WORK_DIR/hostapd-b.log" ]; then
        echo "--- hostapd-b.log" >&2
        tail -40 "$WORK_DIR/hostapd-b.log" >&2
    fi
    exit "$rc"
}
trap 'on_error "$LINENO" "$BASH_COMMAND"' ERR

cat > "$BASE/config/whyfy/config.json" <<'JSON'
{
  "whitelist": []
}
JSON

echo "-- CLI start at login (XDG autostart)"
"$WHYFY_BIN" --enable-login
DESKTOP="$XDG_CONFIG_HOME/autostart/whyfy.desktop"
test -f "$DESKTOP"
grep -q '^\[Desktop Entry\]$' "$DESKTOP"
grep -q '^Name=Whyfy$' "$DESKTOP"
grep -q '^Exec="' "$DESKTOP"
"$WHYFY_BIN" --disable-login
test ! -e "$DESKTOP"

echo "-- starting Whyfy app"
"$WHYFY_BIN" > "$BASE/app.out" 2>&1 &
APP_PID=$!
cleanup_app() {
    if kill -0 "$APP_PID" 2>/dev/null; then
        kill "$APP_PID" 2>/dev/null || true
        wait "$APP_PID" 2>/dev/null || true
    fi
}
trap cleanup_app EXIT

switched=0
for _ in $(seq 1 1500); do
    if ! kill -0 "$APP_PID" 2>/dev/null; then
        echo "Whyfy exited before switching" >&2
        cat "$BASE/app.out" >&2 || true
        exit 1
    fi
    if [ -f "$STATUS" ] && grep -q "^ssid: ${TARGET_SSID}$" "$STATUS" &&
       [ -f "$LOG" ] && grep -q "switched to ${TARGET_SSID}$" "$LOG"; then
        switched=1
        break
    fi
    sleep 0.1
done
if [ "$switched" -ne 1 ]; then
    echo "FAIL: Whyfy did not switch to $TARGET_SSID" >&2
    cat "$BASE/app.out" >&2 || true
    if [ -f "$STATUS" ]; then
        cat "$STATUS" >&2
    fi
    exit 1
fi

echo "-- app switched; checking logs"
test -f "$LOG"
grep -q 'whyfy starting' "$LOG"
grep -q "connected to ${INITIAL_SSID}" "$LOG"
grep -q "switching to ${TARGET_SSID}: stronger signal passed threshold and 3 confirmations" "$LOG"
grep -q "switched to ${TARGET_SSID}" "$LOG"
# Every log line starts with the contract timestamp.
if grep -Ev '^[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2} ' "$LOG" >/dev/null; then
    echo "FAIL: log line without timestamp prefix" >&2
    grep -Ev '^[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2} ' "$LOG" | head -5 >&2
    exit 1
fi
echo "-- app log proof"
grep -E 'connected to |switching to |switched to ' "$LOG"

echo "-- single instance"
timeout 5 "$WHYFY_BIN" > "$BASE/second.out" 2>&1
kill -0 "$APP_PID"

echo "-- CLI status"
timeout 5 "$WHYFY_BIN" --status > "$BASE/status.out"
grep -q "ssid: ${TARGET_SSID}" "$BASE/status.out"

echo "-- CLI scan"
timeout 25 "$WHYFY_BIN" --scan > "$BASE/scan.out"
cat "$BASE/scan.out"
grep -q "${TARGET_SSID}" "$BASE/scan.out"
grep -Eq '[0-9]+ dBm' "$BASE/scan.out"

echo "-- probe current network after switch"
"$PROBE_BIN" current > "$BASE/current.out"
grep -qx 'current.result=1' "$BASE/current.out"
grep -qx "current.ssid=${TARGET_SSID}" "$BASE/current.out"
grep -Eq '^current\.rssi=-[0-9]+$' "$BASE/current.out"

echo "app checks passed (auto switch ${INITIAL_SSID} -> ${TARGET_SSID})"
