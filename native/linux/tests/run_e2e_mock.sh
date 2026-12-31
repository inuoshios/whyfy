#!/usr/bin/env bash
# Simulated proof through the NetworkManager D-Bus mock. Used when the runner
# kernel cannot load mac80211_hwsim. Clearly labeled as mocked in its output.
set -euo pipefail

WHYFY_BIN=$1
PROBE_BIN=$2
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-mock-XXXXXX")"
MOCK_PID=""
DBUS_PID=""

cleanup() {
    if [ -n "${MOCK_PID}" ] && kill -0 "$MOCK_PID" 2>/dev/null; then
        kill "$MOCK_PID" 2>/dev/null || true
        wait "$MOCK_PID" 2>/dev/null || true
    fi
    if [ -n "${DBUS_PID}" ] && kill -0 "$DBUS_PID" 2>/dev/null; then
        kill "$DBUS_PID" 2>/dev/null || true
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

expect_line() {
    local file=$1
    local pattern=$2
    if ! grep -qxF -- "$pattern" "$file"; then
        echo "FAIL: expected line '$pattern' in $file" >&2
        cat "$file" >&2
        exit 1
    fi
}

expect_regex() {
    local file=$1
    local pattern=$2
    if ! grep -Eq -- "$pattern" "$file"; then
        echo "FAIL: expected /$pattern/ in $file" >&2
        cat "$file" >&2
        exit 1
    fi
}

echo "== MOCKED NetworkManager D-Bus proof (not real radios) =="

dbus-daemon --session --fork --print-address=1 --print-pid=1 > "$WORK/dbus.info"
DBUS_ADDR="$(sed -n '1p' "$WORK/dbus.info")"
DBUS_PID="$(sed -n '2p' "$WORK/dbus.info")"
test -n "$DBUS_ADDR"
test -n "$DBUS_PID"

export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_ADDR"
export WF_MOCK_OFF_FILE="$WORK/wifi-off"
export WF_MOCK_READY="$WORK/mock.ready"
export WF_MOCK_DELAY_FILE="$WORK/mock-delay"
: > "$WF_MOCK_DELAY_FILE"
export WF_MOCK_SCAN_CONTROL="$WORK/mock-scan"
echo immediate > "$WF_MOCK_SCAN_CONTROL"

python3 "$HERE/nm_mock.py" > "$WORK/mock.log" 2>&1 &
MOCK_PID=$!
for _ in $(seq 1 100); do
    [ -f "$WF_MOCK_READY" ] && break
    if ! kill -0 "$MOCK_PID" 2>/dev/null; then
        echo "mock exited early" >&2
        cat "$WORK/mock.log" >&2
        exit 1
    fi
    sleep 0.1
done
test -f "$WF_MOCK_READY"

echo "-- initial snapshot: location, power, iface, saved SSIDs, scan with dBm"
"$PROBE_BIN" snapshot > "$WORK/snap.txt"
expect_line "$WORK/snap.txt" "location=4"
expect_line "$WORK/snap.txt" "power=1"
expect_line "$WORK/snap.txt" "iface.result=10"
expect_line "$WORK/snap.txt" "iface=wlan-mock0"
expect_line "$WORK/snap.txt" "preferred.result=5"
expect_line "$WORK/snap.txt" "preferred[0]=whyfy-test-a"
expect_line "$WORK/snap.txt" "preferred[1]=whyfy-test-b"
if grep -q 'Profile' "$WORK/snap.txt"; then
    echo "FAIL: saved networks returned connection profile names" >&2
    cat "$WORK/snap.txt" >&2
    exit 1
fi
expect_line "$WORK/snap.txt" "current.result=0"
expect_line "$WORK/snap.txt" "scan.result=1"
expect_line "$WORK/snap.txt" "scan.count=5"
expect_line "$WORK/snap.txt" "scan[0].ssid=whyfy-test-a"
expect_line "$WORK/snap.txt" "scan[0].bssid=02:00:00:00:00:01"
expect_line "$WORK/snap.txt" "scan[0].rssi=-40"
expect_line "$WORK/snap.txt" "scan[0].phy=3"
expect_line "$WORK/snap.txt" "scan[0].security=4"
expect_line "$WORK/snap.txt" "scan[1].ssid=whyfy-test-b"
expect_line "$WORK/snap.txt" "scan[1].rssi=-70"
expect_line "$WORK/snap.txt" "scan[1].phy=4"
expect_line "$WORK/snap.txt" "scan[1].security=4"
# Duplicate SSID stays as two AccessPoint records; hidden/redacted/non-UTF8 are gone.
test "$(grep -c '^scan\[[0-9]*\]\.ssid=whyfy-test-a$' "$WORK/snap.txt")" -eq 2
if grep -q '<redacted>' "$WORK/snap.txt"; then
    echo "FAIL: redacted SSID was returned" >&2
    exit 1
fi
if grep -Eq '^scan\[[0-9]+\]\.ssid=$' "$WORK/snap.txt"; then
    echo "FAIL: empty/hidden SSID was returned" >&2
    exit 1
fi

echo "-- scan waits for a delayed fresh scan instead of returning old results"
echo "delay:4500" > "$WF_MOCK_SCAN_CONTROL"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_delayed.txt"
cat "$WORK/scan_delayed.txt"
expect_line "$WORK/scan_delayed.txt" "scan.result=1"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "scan.delayed_ms=$elapsed"
test "$elapsed" -ge 4300

echo "-- scan fails when no new scan happens"
echo "never" > "$WF_MOCK_SCAN_CONTROL"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_never.txt"
cat "$WORK/scan_never.txt"
expect_line "$WORK/scan_never.txt" "scan.result=-3"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "scan.never_ms=$elapsed"
test "$elapsed" -ge 14000

echo "-- a scan that just finished satisfies a new request"
echo immediate > "$WF_MOCK_SCAN_CONTROL"
"$PROBE_BIN" scan > "$WORK/scan_recent1.txt"
expect_line "$WORK/scan_recent1.txt" "scan.result=1"
echo never > "$WF_MOCK_SCAN_CONTROL"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_recent2.txt"
cat "$WORK/scan_recent2.txt"
expect_line "$WORK/scan_recent2.txt" "scan.result=1"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "scan.recent_ms=$elapsed"
test "$elapsed" -lt 2000
echo immediate > "$WF_MOCK_SCAN_CONTROL"

echo "-- failed joins map to contract codes"
"$PROBE_BIN" join whyfy-test-missing > "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-12"
"$PROBE_BIN" join whyfy-test-denied > "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-23"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-24"
"$PROBE_BIN" join whyfy-not-saved > "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-23"
"$PROBE_BIN" join-invalid > "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.invalid.result=-1"

echo "-- Wi-Fi off"
touch "$WF_MOCK_OFF_FILE"
"$PROBE_BIN" snapshot > "$WORK/off.txt"
expect_line "$WORK/off.txt" "power=0"
expect_line "$WORK/off.txt" "current.result=0"
expect_line "$WORK/off.txt" "scan.result=-2"
"$PROBE_BIN" join whyfy-test-b > "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-2"
rm -f "$WF_MOCK_OFF_FILE"

echo "-- join saved network B by SSID (profile name differs)"
"$PROBE_BIN" join whyfy-test-b > "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=1"
expect_line "$WORK/j.txt" "join.ssid.detail=0"
"$PROBE_BIN" current > "$WORK/current.txt"
expect_line "$WORK/current.txt" "current.result=1"
expect_line "$WORK/current.txt" "current.ssid=whyfy-test-b"
expect_line "$WORK/current.txt" "current.bssid=02:00:00:00:00:02"
expect_line "$WORK/current.txt" "current.rssi=-70"
expect_line "$WORK/current.txt" "current.phy=4"
expect_line "$WORK/current.txt" "current.security=4"

echo "-- slow NetworkManager: main-thread reads stay fast and keep cached current"
"$PROBE_BIN" latency "$WF_MOCK_DELAY_FILE" > "$WORK/latency.txt"
cat "$WORK/latency.txt"
expect_line "$WORK/latency.txt" "latency.ok=1"
expect_line "$WORK/latency.txt" "latency.current_same_ssid=1"
sleep 1.3

echo "-- failed join restores the previous network"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/jroll.txt"
cat "$WORK/jroll.txt"
expect_line "$WORK/jroll.txt" "join.ssid.result=-24"
"$PROBE_BIN" current > "$WORK/current_rollback.txt"
cat "$WORK/current_rollback.txt"
expect_line "$WORK/current_rollback.txt" "current.result=1"
expect_line "$WORK/current_rollback.txt" "current.ssid=whyfy-test-b"

echo "-- full Whyfy app auto-switches B -> A"
bash "$HERE/app_checks.sh" "$WHYFY_BIN" "$PROBE_BIN" "$WORK" whyfy-test-b whyfy-test-a

echo "MOCKED NetworkManager D-Bus proof passed"
