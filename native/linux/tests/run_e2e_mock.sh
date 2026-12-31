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

proc_cpu_ms() {
    awk -v clk="$(getconf CLK_TCK)" \
        '{ printf "%.0f", ($14 + $15) * 1000 / clk }' "/proc/$1/stat"
}

nm_call_count() {
    grep '^method call ' "$1" | grep -c 'destination=org.freedesktop.NetworkManager' || true
}

mock_disconnect() {
    python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
dev = bus.get_object("org.freedesktop.NetworkManager",
                     "/org/freedesktop/NetworkManager/Devices/0")
dev.Disconnect(dbus_interface="org.freedesktop.NetworkManager.Device")
PY
}

mock_connection_down() {
    python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
dev = bus.get_object("org.freedesktop.NetworkManager",
                     "/org/freedesktop/NetworkManager/Devices/0")
active = dev.Get("org.freedesktop.NetworkManager.Device", "ActiveConnection",
                 dbus_interface="org.freedesktop.DBus.Properties")
nm = bus.get_object("org.freedesktop.NetworkManager",
                    "/org/freedesktop/NetworkManager")
nm.DeactivateConnection(dbus.ObjectPath(str(active)),
                        dbus_interface="org.freedesktop.NetworkManager")
PY
}

expect_no_user_reasons() {
    local file=$1
    if grep -Eq '^device [^ ]+ [0-9]+ 39$|^active [^ ]+ [0-9]+ 2$' "$file"; then
        echo "FAIL: NetworkManager user-action reason appeared during Whyfy's own replacement" >&2
        cat "$file" >&2
        exit 1
    fi
}

start_fresh_mock() {
    local tag=$1
    if [ -n "${MOCK_PID:-}" ] && kill -0 "$MOCK_PID" 2>/dev/null; then
        kill "$MOCK_PID" 2>/dev/null || true
        wait "$MOCK_PID" 2>/dev/null || true
    fi
    rm -f "$WF_MOCK_READY" "$WF_MOCK_OFF_FILE" "$WF_MOCK_NO_ADAPTER_FILE" \
        "$WF_MOCK_HANG_FILE" "$WF_MOCK_FAIL_KIND_FILE" "$WF_MOCK_FAIL_REASON_FILE" \
        "$WF_MOCK_SUCCESS_DELAY_FILE" "$WF_MOCK_SWITCH_ON_ROLLBACK_FILE"
    echo 0 > "$WF_MOCK_DELAY_FILE"
    echo 0 > "$WF_MOCK_SETTINGS_DELAY_FILE"
    echo 0 > "$WF_MOCK_ACTIVATE_DELAY_FILE"
    echo 0 > "$WF_MOCK_REQUEST_SCAN_DELAY_FILE"
    echo immediate > "$WF_MOCK_SCAN_CONTROL"
    python3 "$HERE/nm_mock.py" > "$WORK/mock_fresh_${tag}.log" 2>&1 &
    MOCK_PID=$!
    for _ in $(seq 1 100); do
        [ -f "$WF_MOCK_READY" ] && return 0
        if ! kill -0 "$MOCK_PID" 2>/dev/null; then
            echo "mock exited early" >&2
            cat "$WORK/mock_fresh_${tag}.log" >&2
            exit 1
        fi
        sleep 0.05
    done
    echo "mock did not become ready" >&2
    cat "$WORK/mock_fresh_${tag}.log" >&2
    exit 1
}

wait_current_state() {
    local want=$1
    local file=$2
    local matched=0
    for _ in $(seq 1 60); do
        "$PROBE_BIN" current > "$file"
        if grep -qxF "$want" "$file"; then
            matched=1
            break
        fi
        sleep 0.1
    done
    test "$matched" -eq 1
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
export WF_MOCK_SETTINGS_DELAY_FILE="$WORK/mock-settings-delay"
echo 0 > "$WF_MOCK_SETTINGS_DELAY_FILE"
export WF_MOCK_STATS_FILE="$WORK/mock-stats"
export WF_MOCK_SCAN_CONTROL="$WORK/mock-scan"
echo immediate > "$WF_MOCK_SCAN_CONTROL"
export WF_MOCK_ACTIVATION_LOG="$WORK/activations.log"
: > "$WF_MOCK_ACTIVATION_LOG"
export WF_MOCK_ACTIVATE_DELAY_FILE="$WORK/mock-activate-delay"
echo 0 > "$WF_MOCK_ACTIVATE_DELAY_FILE"
export WF_MOCK_BAD_DETAILS_FILE="$WORK/mock-bad-details"
export WF_MOCK_HW_PROP_FILE="$WORK/mock-hw-prop"
export WF_MOCK_HANG_FILE="$WORK/mock-hang"
export WF_MOCK_NO_ADAPTER_FILE="$WORK/mock-no-adapter"
export WF_MOCK_SWITCH_ON_ROLLBACK_FILE="$WORK/mock-switch-rollback"
export WF_MOCK_FAIL_REASON_FILE="$WORK/mock-fail-reason"
export WF_MOCK_FAIL_KIND_FILE="$WORK/mock-fail-kind"
export WF_MOCK_SUCCESS_DELAY_FILE="$WORK/mock-success-delay"
export WF_MOCK_SIGNAL_LOG="$WORK/mock-signals.log"
: > "$WF_MOCK_SIGNAL_LOG"
export WF_MOCK_REQUEST_SCAN_DELAY_FILE="$WORK/mock-request-scan-delay"
export WF_MOCK_AP_C=1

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

echo "-- only a missing WirelessHardwareEnabled property means hardware enabled"
echo missing > "$WF_MOCK_HW_PROP_FILE"
"$PROBE_BIN" power > "$WORK/hw.txt"
cat "$WORK/hw.txt"
expect_line "$WORK/hw.txt" "power=1"
echo error > "$WF_MOCK_HW_PROP_FILE"
"$PROBE_BIN" power > "$WORK/hw.txt"
cat "$WORK/hw.txt"
expect_line "$WORK/hw.txt" "power=-1"
rm -f "$WF_MOCK_HW_PROP_FILE"

echo "-- initial snapshot: location, power, iface, saved SSIDs, scan with dBm"
"$PROBE_BIN" snapshot > "$WORK/snap.txt"
expect_line "$WORK/snap.txt" "location=4"
expect_line "$WORK/snap.txt" "power=1"
expect_line "$WORK/snap.txt" "iface.result=10"
expect_line "$WORK/snap.txt" "iface=wlan-mock0"
expect_line "$WORK/snap.txt" "preferred.result=6"
expect_line "$WORK/snap.txt" "preferred[0]=whyfy-test-a"
expect_line "$WORK/snap.txt" "preferred[1]=whyfy-test-b"
grep -qxF 'preferred[5]=whyfy-test-bssid' "$WORK/snap.txt"
if grep '^preferred' "$WORK/snap.txt" | grep -q 'Profile'; then
    echo "FAIL: saved networks returned connection profile names" >&2
    cat "$WORK/snap.txt" >&2
    exit 1
fi
if grep '^preferred' "$WORK/snap.txt" | grep -q 'whyfy-hotspot\|whyfy-other-iface\|whyfy-test-broken'; then
    echo "FAIL: hotspot, other-adapter or broken saved network was listed" >&2
    cat "$WORK/snap.txt" >&2
    exit 1
fi
expect_line "$WORK/snap.txt" "current.result=0"
expect_line "$WORK/snap.txt" "scan.result=1"
expect_line "$WORK/snap.txt" "scan.count=9"
expect_line "$WORK/snap.txt" "scan[0].ssid=whyfy-test-a"
expect_line "$WORK/snap.txt" "scan[0].bssid=02:00:00:00:00:01"
expect_line "$WORK/snap.txt" "scan[0].rssi=-40"
expect_line "$WORK/snap.txt" "scan[0].phy=3"
expect_line "$WORK/snap.txt" "scan[0].security=4"
expect_line "$WORK/snap.txt" "scan[1].ssid=whyfy-test-b"
expect_line "$WORK/snap.txt" "scan[1].rssi=-70"
expect_line "$WORK/snap.txt" "scan[1].phy=4"
expect_line "$WORK/snap.txt" "scan[1].security=4"
expect_line "$WORK/snap.txt" "scan[5].ssid=whyfy-hotspot"
expect_line "$WORK/snap.txt" "scan[6].ssid=whyfy-test-bssid"
expect_line "$WORK/snap.txt" "scan[7].ssid=whyfy-other-iface"
expect_line "$WORK/snap.txt" "scan[8].ssid=whyfy-test-c"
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

echo "-- scan waits through NetworkManager's 8 s limit between scans while connected"
sleep 2.3
echo "delay:8500" > "$WF_MOCK_SCAN_CONTROL"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_limit.txt"
cat "$WORK/scan_limit.txt"
expect_line "$WORK/scan_limit.txt" "scan.result=1"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "scan.limit_ms=$elapsed"
test "$elapsed" -ge 8300
test "$elapsed" -lt 12000
echo immediate > "$WF_MOCK_SCAN_CONTROL"

echo "-- scan fails within its 12 s deadline when D-Bus calls hang"
sleep 2.3
echo immediate > "$WF_MOCK_SCAN_CONTROL"
echo 3000 > "$WF_MOCK_DELAY_FILE"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_hang.txt"
cat "$WORK/scan_hang.txt"
expect_line "$WORK/scan_hang.txt" "scan.result=-3"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "scan.hang_ms=$elapsed"
test "$elapsed" -lt 16000
echo 0 > "$WF_MOCK_DELAY_FILE"

echo "-- scan waits for a delayed fresh scan instead of returning old results"
sleep 2.3
echo "delay:4500" > "$WF_MOCK_SCAN_CONTROL"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_delayed.txt"
cat "$WORK/scan_delayed.txt"
expect_line "$WORK/scan_delayed.txt" "scan.result=1"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "scan.delayed_ms=$elapsed"
test "$elapsed" -ge 4300

echo "-- scan fails when no new scan happens"
sleep 2.3
echo "never" > "$WF_MOCK_SCAN_CONTROL"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_never.txt"
cat "$WORK/scan_never.txt"
expect_line "$WORK/scan_never.txt" "scan.result=-3"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "scan.never_ms=$elapsed"
test "$elapsed" -ge 10000
test "$elapsed" -lt 16000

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
t0=$(date +%s%3N)
"$PROBE_BIN" join whyfy-test-missing > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-12"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "join.missing_ms=$elapsed"
test "$elapsed" -ge 8500
test "$elapsed" -lt 14000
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

echo "-- join saved network B by SSID (refused profile then next candidate)"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-test-b > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=1"
expect_line "$WORK/j.txt" "join.ssid.detail=0"
grep -qxF 'Profile Refused' "$WF_MOCK_ACTIVATION_LOG"
grep -qxF 'Profile Two' "$WF_MOCK_ACTIVATION_LOG"
refused_line=$(grep -n '^Profile Refused$' "$WF_MOCK_ACTIVATION_LOG" | cut -d: -f1)
two_line=$(grep -n '^Profile Two$' "$WF_MOCK_ACTIVATION_LOG" | cut -d: -f1)
test "$refused_line" -lt "$two_line"
"$PROBE_BIN" current > "$WORK/current.txt"
expect_line "$WORK/current.txt" "current.result=1"
expect_line "$WORK/current.txt" "current.ssid=whyfy-test-b"
expect_line "$WORK/current.txt" "current.bssid=02:00:00:00:00:02"
expect_line "$WORK/current.txt" "current.rssi=-70"
expect_line "$WORK/current.txt" "current.phy=4"
expect_line "$WORK/current.txt" "current.security=4"

echo "-- detail-less current/scan report unknown security, current stays connected"
touch "$WF_MOCK_BAD_DETAILS_FILE"
"$PROBE_BIN" current > "$WORK/bad_current.txt"
cat "$WORK/bad_current.txt"
expect_line "$WORK/bad_current.txt" "current.result=1"
expect_line "$WORK/bad_current.txt" "current.ssid=whyfy-test-b"
expect_line "$WORK/bad_current.txt" "current.security=-1"
"$PROBE_BIN" scan > "$WORK/bad_scan.txt"
cat "$WORK/bad_scan.txt"
expect_line "$WORK/bad_scan.txt" "scan.result=1"
expect_line "$WORK/bad_scan.txt" "scan[0].security=-1"
rm -f "$WF_MOCK_BAD_DETAILS_FILE"

echo "-- slow NetworkManager: main-thread reads stay fast and keep cached current"
"$PROBE_BIN" latency "$WF_MOCK_DELAY_FILE" > "$WORK/latency.txt"
cat "$WORK/latency.txt"
expect_line "$WORK/latency.txt" "latency.ok=1"
expect_line "$WORK/latency.txt" "latency.current_same_ssid=1"
sleep 1.3

echo "-- hotspot and other-adapter saved profiles are never activated"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-hotspot > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-23"
"$PROBE_BIN" join whyfy-other-iface > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-23"
if grep -q 'Profile Hotspot\|Profile Other Adapter' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: hotspot or other-adapter profile was activated" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi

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

echo "-- BSSID-bound saved profiles: wrong BSSID skipped, matching BSSID used"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-test-bssid > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=1"
"$PROBE_BIN" current > "$WORK/current_bssid.txt"
cat "$WORK/current_bssid.txt"
expect_line "$WORK/current_bssid.txt" "current.ssid=whyfy-test-bssid"
expect_line "$WORK/current_bssid.txt" "current.bssid=02:00:00:00:00:0a"
grep -qxF 'Profile BSSID Right' "$WF_MOCK_ACTIVATION_LOG"
if grep -qxF 'Profile BSSID Wrong' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: mismatched-BSSID profile was activated" >&2
    exit 1
fi

echo "-- activation D-Bus timeout maps to timeout code (-14), not no-adapter"
echo 5000 > "$WF_MOCK_ACTIVATE_DELAY_FILE"
t0=$(date +%s%3N)
"$PROBE_BIN" join whyfy-test-a > "$WORK/jtimeout.txt"
cat "$WORK/jtimeout.txt"
expect_line "$WORK/jtimeout.txt" "join.ssid.result=-14"
elapsed=$(( $(date +%s%3N) - t0 ))
echo "join.timeout_ms=$elapsed"
test "$elapsed" -ge 3000
echo 0 > "$WF_MOCK_ACTIVATE_DELAY_FILE"

echo "-- idle connected cost: signals keep D-Bus calls under about 1 per second"
"$PROBE_BIN" join whyfy-test-b > "$WORK/jidle.txt"
cat "$WORK/jidle.txt"
expect_line "$WORK/jidle.txt" "join.ssid.result=1"
sleep 0.3
before_calls=$(sed -n 's/^calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
before_saved=$(sed -n 's/^saved_calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
timeout 25 "$PROBE_BIN" idle 10 > "$WORK/idle.txt"
cat "$WORK/idle.txt"
expect_line "$WORK/idle.txt" "idle.start_rc=1"
expect_line "$WORK/idle.txt" "idle.start_ssid=whyfy-test-b"
expect_line "$WORK/idle.txt" "idle.last_rc=1"
expect_line "$WORK/idle.txt" "idle.last_power=1"
sleep 0.3
after_calls=$(sed -n 's/^calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
after_saved=$(sed -n 's/^saved_calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
idle_calls=$((after_calls - before_calls))
idle_saved=$((after_saved - before_saved))
awk -v c="$idle_calls" 'BEGIN { printf "idle.calls=%d\nidle.calls_per_s=%.2f\n", c, c / 10.0 }'
echo "idle.saved_calls=$idle_saved"
test "$idle_calls" -le 12
test "$idle_saved" -eq 0

echo "-- complete snapshots that exceed 250 ms are kept"
echo 60 > "$WF_MOCK_DELAY_FILE"
timeout 10 "$PROBE_BIN" wait-current 4000 > "$WORK/slow_current.txt"
cat "$WORK/slow_current.txt"
expect_line "$WORK/slow_current.txt" "wait.current_rc=1"
expect_line "$WORK/slow_current.txt" "wait.current_ssid=whyfy-test-b"
expect_line "$WORK/slow_current.txt" "wait.power=1"
slow_ms=$(sed -n 's/^wait\.current_ms=//p' "$WORK/slow_current.txt")
echo "slow.current_ms=$slow_ms"
test "$slow_ms" -ge 250
test "$slow_ms" -lt 2500
echo 0 > "$WF_MOCK_DELAY_FILE"

echo "-- many saved profiles loading slower than 250 ms still finish and keep state fresh"
echo 80 > "$WF_MOCK_SETTINGS_DELAY_FILE"
timeout 10 "$PROBE_BIN" wait-preferred 5000 6 > "$WORK/slow_preferred.txt"
cat "$WORK/slow_preferred.txt"
expect_line "$WORK/slow_preferred.txt" "wait.preferred_count=6"
expect_line "$WORK/slow_preferred.txt" "wait.preferred_current_rc=1"
expect_line "$WORK/slow_preferred.txt" "wait.preferred_current_ssid=whyfy-test-b"
slow_pref_ms=$(sed -n 's/^wait\.preferred_ms=//p' "$WORK/slow_preferred.txt")
echo "slow.preferred_ms=$slow_pref_ms"
test "$slow_pref_ms" -ge 250
test "$slow_pref_ms" -lt 3000
echo 0 > "$WF_MOCK_SETTINGS_DELAY_FILE"

echo "-- create the third network whyfy-test-c like another NetworkManager client would"
PROFILE_THREE=$(python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
settings_obj = bus.get_object("org.freedesktop.NetworkManager",
                              "/org/freedesktop/NetworkManager/Settings")
settings = dbus.Dictionary({
    "connection": dbus.Dictionary({
        "id": dbus.String("Profile Three"),
        "type": dbus.String("802-11-wireless"),
        "interface-name": dbus.String("wlan-mock0"),
    }, signature="sv"),
    "802-11-wireless": dbus.Dictionary({
        "ssid": dbus.Array([dbus.Byte(b) for b in b"whyfy-test-c"], signature="y"),
        "mode": dbus.String("infrastructure"),
    }, signature="sv"),
}, signature="sa{sv}")
path = settings_obj.AddConnection(
    settings, dbus_interface="org.freedesktop.NetworkManager.Settings")
print(str(path))
PY
)
test -n "$PROFILE_THREE"
echo "profile.three=$PROFILE_THREE"

echo "-- change detection: current network update seen within about a second"
rm -f "$WORK/trigger-current"
"$PROBE_BIN" detect-current "$WORK/trigger-current" whyfy-test-c 4000 > "$WORK/detect_current.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.ready=1$' "$WORK/detect_current.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-current"
python3 - "$DBUS_ADDR" "$PROFILE_THREE" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
wait "$DPID"
cat "$WORK/detect_current.txt"
expect_line "$WORK/detect_current.txt" "detect.current_ok=1"
expect_line "$WORK/detect_current.txt" "detect.current_ssid=whyfy-test-c"
detect_ms=$(sed -n 's/^detect\.current_ms=//p' "$WORK/detect_current.txt")
echo "detect.current_ms=$detect_ms"
test "$detect_ms" -lt 1500

echo "-- change detection: saved connection removed, added and updated within about a second"
rm -f "$WORK/trigger-saved"
"$PROBE_BIN" detect-saved "$WORK/trigger-saved" whyfy-test-missing 0 4000 > "$WORK/detect_remove.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.saved_ready=1$' "$WORK/detect_remove.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-saved"
python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
c = bus.get_object("org.freedesktop.NetworkManager",
                   "/org/freedesktop/NetworkManager/Settings/3")
c.Delete(dbus_interface="org.freedesktop.NetworkManager.Settings.Connection")
PY
wait "$DPID"
cat "$WORK/detect_remove.txt"
expect_line "$WORK/detect_remove.txt" "detect.saved_ok=1"
remove_ms=$(sed -n 's/^detect\.saved_ms=//p' "$WORK/detect_remove.txt")
echo "detect.saved_remove_ms=$remove_ms"
test "$remove_ms" -lt 1500

rm -f "$WORK/trigger-saved"
"$PROBE_BIN" detect-saved "$WORK/trigger-saved" whyfy-new 1 4000 > "$WORK/detect_add.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.saved_ready=1$' "$WORK/detect_add.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-saved"
NEW_PROFILE=$(python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
settings_obj = bus.get_object("org.freedesktop.NetworkManager",
                              "/org/freedesktop/NetworkManager/Settings")
settings = dbus.Dictionary({
    "connection": dbus.Dictionary({
        "id": dbus.String("Profile New"),
        "type": dbus.String("802-11-wireless"),
        "interface-name": dbus.String("wlan-mock0"),
    }, signature="sv"),
    "802-11-wireless": dbus.Dictionary({
        "ssid": dbus.Array([dbus.Byte(b) for b in b"whyfy-new"], signature="y"),
        "mode": dbus.String("infrastructure"),
    }, signature="sv"),
}, signature="sa{sv}")
path = settings_obj.AddConnection(
    settings, dbus_interface="org.freedesktop.NetworkManager.Settings")
print(str(path))
PY
)
wait "$DPID"
cat "$WORK/detect_add.txt"
expect_line "$WORK/detect_add.txt" "detect.saved_ok=1"
add_ms=$(sed -n 's/^detect\.saved_ms=//p' "$WORK/detect_add.txt")
echo "detect.saved_add_ms=$add_ms"
test "$add_ms" -lt 1500

rm -f "$WORK/trigger-saved"
"$PROBE_BIN" detect-saved "$WORK/trigger-saved" whyfy-renamed 1 4000 > "$WORK/detect_update.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.saved_ready=1$' "$WORK/detect_update.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-saved"
python3 - "$DBUS_ADDR" "$NEW_PROFILE" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
c = bus.get_object("org.freedesktop.NetworkManager", sys.argv[2])
settings = dbus.Dictionary({
    "802-11-wireless": dbus.Dictionary({
        "ssid": dbus.Array([dbus.Byte(b) for b in b"whyfy-renamed"], signature="y"),
    }, signature="sv"),
}, signature="sa{sv}")
c.Update(settings, dbus_interface="org.freedesktop.NetworkManager.Settings.Connection")
PY
wait "$DPID"
cat "$WORK/detect_update.txt"
expect_line "$WORK/detect_update.txt" "detect.saved_ok=1"
update_ms=$(sed -n 's/^detect\.saved_ms=//p' "$WORK/detect_update.txt")
echo "detect.saved_update_ms=$update_ms"
test "$update_ms" -lt 1500

echo "-- save a missing-target profile again for takeover-wait tests"
PROFILE_MISSING=$(python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
settings_obj = bus.get_object("org.freedesktop.NetworkManager",
                              "/org/freedesktop/NetworkManager/Settings")
settings = dbus.Dictionary({
    "connection": dbus.Dictionary({
        "id": dbus.String("Profile Missing Again"),
        "type": dbus.String("802-11-wireless"),
        "interface-name": dbus.String("wlan-mock0"),
    }, signature="sv"),
    "802-11-wireless": dbus.Dictionary({
        "ssid": dbus.Array([dbus.Byte(b) for b in b"whyfy-test-missing"], signature="y"),
        "mode": dbus.String("infrastructure"),
    }, signature="sv"),
}, signature="sa{sv}")
path = settings_obj.AddConnection(
    settings, dbus_interface="org.freedesktop.NetworkManager.Settings")
print(str(path))
PY
)
test -n "$PROFILE_MISSING"

echo "-- takeover before ActivateConnection: user choice is not overridden"
"$PROBE_BIN" join whyfy-test-a > "$WORK/tb0.txt"
expect_line "$WORK/tb0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo 200 > "$WF_MOCK_SETTINGS_DELAY_FILE"
saved_before=$(sed -n 's/^saved_calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
"$PROBE_BIN" join whyfy-test-b > "$WORK/takeover_before.txt" &
JPID=$!
for _ in $(seq 1 200); do
    saved_now=$(sed -n 's/^saved_calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
    if [ "${saved_now:-0}" -gt "${saved_before:-0}" ]; then
        break
    fi
    sleep 0.02
done
sleep 0.1
echo "takeover.before_activation.from=whyfy-test-a"
echo "takeover.before_activation.join=whyfy-test-b"
echo "takeover.before_activation.user=whyfy-test-c"
python3 - "$DBUS_ADDR" "$PROFILE_THREE" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
wait "$JPID"
echo 0 > "$WF_MOCK_SETTINGS_DELAY_FILE"
cat "$WORK/takeover_before.txt"
expect_line "$WORK/takeover_before.txt" "join.ssid.result=-24"
if grep -q '^Profile Refused$\|^Profile Two$' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: Whyfy activated its target after the user switched before ActivateConnection" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
current_c=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/tb_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-c' "$WORK/tb_current.txt"; then
        current_c=1
        break
    fi
    sleep 0.1
done
test "$current_c" -eq 1
echo "takeover.before_activation.kept=whyfy-test-c"

echo "-- takeover during missing-target scan wait stops at once"
"$PROBE_BIN" join whyfy-test-a > "$WORK/tw0.txt"
expect_line "$WORK/tw0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-test-missing > "$WORK/takeover_wait.txt" &
JPID=$!
sleep 0.5
echo "takeover.missing_wait.from=whyfy-test-a"
echo "takeover.missing_wait.join=whyfy-test-missing"
echo "takeover.missing_wait.user=whyfy-test-c"
python3 - "$DBUS_ADDR" "$PROFILE_THREE" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
cat "$WORK/takeover_wait.txt"
echo "takeover.missing_wait.ms=$taken_ms"
expect_line "$WORK/takeover_wait.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
if grep -q '^Profile Missing Again$' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: Whyfy activated the missing target after the user switched during the scan wait" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
current_c=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/tw_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-c' "$WORK/tw_current.txt"; then
        current_c=1
        break
    fi
    sleep 0.1
done
test "$current_c" -eq 1
echo "takeover.missing_wait.kept=whyfy-test-c"

echo "-- takeover after a disconnected start: user connecting counts as takeover"
python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
dev = bus.get_object("org.freedesktop.NetworkManager",
                     "/org/freedesktop/NetworkManager/Devices/0")
dev.Disconnect(dbus_interface="org.freedesktop.NetworkManager.Device")
PY
sleep 0.5
"$PROBE_BIN" current > "$WORK/td0.txt"
expect_line "$WORK/td0.txt" "current.result=0"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-test-missing > "$WORK/takeover_disc.txt" &
JPID=$!
sleep 0.5
echo "takeover.disconnected_start.from=none"
echo "takeover.disconnected_start.join=whyfy-test-missing"
echo "takeover.disconnected_start.user=whyfy-test-c"
python3 - "$DBUS_ADDR" "$PROFILE_THREE" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
cat "$WORK/takeover_disc.txt"
echo "takeover.disconnected_start.ms=$taken_ms"
expect_line "$WORK/takeover_disc.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
if grep -q '^Profile Missing Again$' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: Whyfy activated the missing target after a user connection from disconnected" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
current_c=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/td_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-c' "$WORK/td_current.txt"; then
        current_c=1
        break
    fi
    sleep 0.1
done
test "$current_c" -eq 1
echo "takeover.disconnected_start.kept=whyfy-test-c"

echo "-- takeover before rollback leaves the user's choice alone"
"$PROBE_BIN" join whyfy-test-a > "$WORK/tbr0.txt"
expect_line "$WORK/tbr0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo "$PROFILE_THREE" > "$WF_MOCK_SWITCH_ON_ROLLBACK_FILE"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/takeover_before_rollback.txt"
rm -f "$WF_MOCK_SWITCH_ON_ROLLBACK_FILE"
cat "$WORK/takeover_before_rollback.txt"
expect_line "$WORK/takeover_before_rollback.txt" "join.ssid.result=-24"
if grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback reactivated Profile One after the user switched before rollback" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
current_c=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/tbr_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-c' "$WORK/tbr_current.txt"; then
        current_c=1
        break
    fi
    sleep 0.1
done
test "$current_c" -eq 1
echo "takeover.before_rollback.kept=whyfy-test-c"

echo "-- takeover during rollback stops waiting at once"
"$PROBE_BIN" join whyfy-test-a > "$WORK/tdr0.txt"
expect_line "$WORK/tdr0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-a > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/takeover_during_rollback.txt" &
JPID=$!
rollback_started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Failing' "$WF_MOCK_ACTIVATION_LOG" &&
       grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
        rollback_started=1
        break
    fi
    sleep 0.05
done
if [ "$rollback_started" -ne 1 ]; then
    echo "FAIL: rollback never started activating Profile One" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "takeover.during_rollback.from=whyfy-test-a"
echo "takeover.during_rollback.join=whyfy-test-fail"
echo "takeover.during_rollback.user=whyfy-test-c"
python3 - "$DBUS_ADDR" "$PROFILE_THREE" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
rm -f "$WF_MOCK_HANG_FILE"
cat "$WORK/takeover_during_rollback.txt"
echo "takeover.during_rollback.ms=$taken_ms"
expect_line "$WORK/takeover_during_rollback.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
three_line=$(grep -n '^Profile Three$' "$WF_MOCK_ACTIVATION_LOG" | tail -1 | cut -d: -f1)
if [ -n "$three_line" ] && tail -n +"$three_line" "$WF_MOCK_ACTIVATION_LOG" | grep -qxF 'Profile One'; then
    echo "FAIL: rollback continued over the user's connection choice" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
current_c=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/tdr_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-c' "$WORK/tdr_current.txt"; then
        current_c=1
        break
    fi
    sleep 0.1
done
test "$current_c" -eq 1
echo "takeover.during_rollback.kept=whyfy-test-c"

echo "-- join preempted by another connection stops at once and does not roll back"
"$PROBE_BIN" join whyfy-test-a > "$WORK/jtakeover_start.txt"
cat "$WORK/jtakeover_start.txt"
expect_line "$WORK/jtakeover_start.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-b > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-b > "$WORK/jtakeover.txt" &
JOIN_PID=$!
started=0
for _ in $(seq 1 100); do
    if grep -qxF "Profile Two" "$WF_MOCK_ACTIVATION_LOG"; then
        started=1
        break
    fi
    sleep 0.05
done
if [ "$started" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-b never started activating" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "takeover.from=whyfy-test-a"
echo "takeover.join=whyfy-test-b"
echo "takeover.user=whyfy-test-c"
python3 - "$DBUS_ADDR" "$PROFILE_THREE" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
taken_ms0=$(date +%s%3N)
wait "$JOIN_PID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
cat "$WORK/jtakeover.txt"
echo "takeover.join_ms=$taken_ms"
expect_line "$WORK/jtakeover.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 5000
# Profile One must not have been reactivated after the user's Profile Three.
three_line=$(grep -n '^Profile Three$' "$WF_MOCK_ACTIVATION_LOG" | tail -1 | cut -d: -f1)
if [ -n "$three_line" ] && tail -n +"$three_line" "$WF_MOCK_ACTIVATION_LOG" | grep -qxF 'Profile One'; then
    echo "FAIL: rollback overrode the user's connection choice" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
rm -f "$WF_MOCK_HANG_FILE"
current_c=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/current_takeover.txt"
    if grep -qxF 'current.ssid=whyfy-test-c' "$WORK/current_takeover.txt"; then
        current_c=1
        break
    fi
    sleep 0.1
done
cat "$WORK/current_takeover.txt"
test "$current_c" -eq 1
echo "takeover.kept=whyfy-test-c"

echo "-- user choosing the same target as a new active connection is success, never rollback"
"$PROBE_BIN" join whyfy-test-a > "$WORK/st0.txt"
expect_line "$WORK/st0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-b > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-b > "$WORK/sametarget.txt" &
JPID=$!
same_started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Two' "$WF_MOCK_ACTIVATION_LOG"; then
        same_started=1
        break
    fi
    sleep 0.05
done
if [ "$same_started" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-b never started activating" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
rm -f "$WF_MOCK_HANG_FILE"
echo "same_target.from=whyfy-test-a"
echo "same_target.join=whyfy-test-b"
echo "same_target.user=whyfy-test-b"
python3 - "$DBUS_ADDR" "/org/freedesktop/NetworkManager/Settings/2" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
cat "$WORK/sametarget.txt"
echo "same_target.ms=$taken_ms"
expect_line "$WORK/sametarget.txt" "join.ssid.result=1"
test "$taken_ms" -lt 3000
if grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback overrode an activated target connection" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
current_b=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/st_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-b' "$WORK/st_current.txt"; then
        current_b=1
        break
    fi
    sleep 0.1
done
test "$current_b" -eq 1
echo "same_target.kept=whyfy-test-b"

echo "-- returning to the old network stops at once instead of waiting for timeout"
"$PROBE_BIN" join whyfy-test-a > "$WORK/ro0.txt"
expect_line "$WORK/ro0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-b > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-b > "$WORK/returnold.txt" &
JPID=$!
return_started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Two' "$WF_MOCK_ACTIVATION_LOG"; then
        return_started=1
        break
    fi
    sleep 0.05
done
if [ "$return_started" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-b never started activating" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "return_old.from=whyfy-test-b"
echo "return_old.join=whyfy-test-b"
echo "return_old.user=whyfy-test-a"
python3 - "$DBUS_ADDR" "/org/freedesktop/NetworkManager/Settings/0" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.ActivateConnection(
    dbus.ObjectPath(sys.argv[2]),
    dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
    dbus.ObjectPath("/"),
    dbus_interface="org.freedesktop.NetworkManager",
)
PY
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
rm -f "$WF_MOCK_HANG_FILE"
cat "$WORK/returnold.txt"
echo "return_old.ms=$taken_ms"
expect_line "$WORK/returnold.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
one_count=$(grep -c '^Profile One$' "$WF_MOCK_ACTIVATION_LOG" || true)
echo "return_old.profile_one_count=$one_count"
test "$one_count" -eq 1
current_a=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/ro_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-a' "$WORK/ro_current.txt"; then
        current_a=1
        break
    fi
    sleep 0.1
done
test "$current_a" -eq 1
echo "return_old.kept=whyfy-test-a"

echo "-- disconnect before activation stands (no activation, no rollback)"
"$PROBE_BIN" join whyfy-test-a > "$WORK/da0.txt"
expect_line "$WORK/da0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo 200 > "$WF_MOCK_SETTINGS_DELAY_FILE"
saved_before=$(sed -n 's/^saved_calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
"$PROBE_BIN" join whyfy-test-b > "$WORK/disc_before_activation.txt" &
JPID=$!
for _ in $(seq 1 200); do
    saved_now=$(sed -n 's/^saved_calls=\([0-9]*\)$/\1/p' "$WF_MOCK_STATS_FILE")
    if [ "${saved_now:-0}" -gt "${saved_before:-0}" ]; then
        break
    fi
    sleep 0.02
done
sleep 0.1
echo "disconnect.before_activation.from=whyfy-test-a"
echo "disconnect.before_activation.join=whyfy-test-b"
mock_disconnect
wait "$JPID"
echo 0 > "$WF_MOCK_SETTINGS_DELAY_FILE"
cat "$WORK/disc_before_activation.txt"
expect_line "$WORK/disc_before_activation.txt" "join.ssid.result=-24"
if grep -q '^Profile Refused$\|^Profile Two$' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: Whyfy activated its target after the user disconnected" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
wait_current_state "current.result=0" "$WORK/da_current.txt"
cat "$WORK/da_current.txt"
echo "disconnect.before_activation.stayed=disconnected"

echo "-- disconnect while waiting for a missing target stands"
"$PROBE_BIN" join whyfy-test-a > "$WORK/dw0.txt"
expect_line "$WORK/dw0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-test-missing > "$WORK/disc_missing_wait.txt" &
JPID=$!
sleep 0.5
echo "disconnect.missing_wait.from=whyfy-test-a"
echo "disconnect.missing_wait.join=whyfy-test-missing"
mock_disconnect
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
cat "$WORK/disc_missing_wait.txt"
echo "disconnect.missing_wait.ms=$taken_ms"
expect_line "$WORK/disc_missing_wait.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
if grep -q '^Profile Missing Again$' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: Whyfy activated the missing target after the user disconnected" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
wait_current_state "current.result=0" "$WORK/dw_current.txt"
cat "$WORK/dw_current.txt"
echo "disconnect.missing_wait.stayed=disconnected"

echo "-- disconnect during activation stands instead of rollback"
"$PROBE_BIN" join whyfy-test-a > "$WORK/dact0.txt"
expect_line "$WORK/dact0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-b > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-b > "$WORK/disc_activation.txt" &
JPID=$!
started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Two' "$WF_MOCK_ACTIVATION_LOG"; then
        started=1
        break
    fi
    sleep 0.05
done
if [ "$started" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-b never started activating" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "disconnect.activation.from=whyfy-test-a"
echo "disconnect.activation.join=whyfy-test-b"
mock_disconnect
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
rm -f "$WF_MOCK_HANG_FILE"
cat "$WORK/disc_activation.txt"
echo "disconnect.activation.ms=$taken_ms"
expect_line "$WORK/disc_activation.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
wait_current_state "current.result=0" "$WORK/dact_current.txt"
cat "$WORK/dact_current.txt"
sleep 0.5
"$PROBE_BIN" current > "$WORK/dact_current2.txt"
expect_line "$WORK/dact_current2.txt" "current.result=0"
if grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback reconnected Profile One after the user disconnect" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "disconnect.activation.stayed=disconnected"

echo "-- connection down during activation stands instead of rollback"
"$PROBE_BIN" join whyfy-test-a > "$WORK/cd0.txt"
expect_line "$WORK/cd0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-b > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-b > "$WORK/cd_activation.txt" &
JPID=$!
started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Two' "$WF_MOCK_ACTIVATION_LOG"; then
        started=1
        break
    fi
    sleep 0.05
done
if [ "$started" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-b never started activating" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "connection_down.activation.from=whyfy-test-a"
echo "connection_down.activation.join=whyfy-test-b"
mock_connection_down
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
rm -f "$WF_MOCK_HANG_FILE"
cat "$WORK/cd_activation.txt"
echo "connection_down.activation.ms=$taken_ms"
expect_line "$WORK/cd_activation.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
wait_current_state "current.result=0" "$WORK/cd_current.txt"
cat "$WORK/cd_current.txt"
sleep 0.5
"$PROBE_BIN" current > "$WORK/cd_current2.txt"
expect_line "$WORK/cd_current2.txt" "current.result=0"
if grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback reconnected Profile One after nmcli connection down" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "connection_down.activation.stayed=disconnected"

echo "-- disconnect after the target failed but before rollback stands"
"$PROBE_BIN" join whyfy-test-a > "$WORK/df0.txt"
expect_line "$WORK/df0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo disconnect > "$WF_MOCK_SWITCH_ON_ROLLBACK_FILE"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/disc_after_fail.txt"
rm -f "$WF_MOCK_SWITCH_ON_ROLLBACK_FILE"
cat "$WORK/disc_after_fail.txt"
expect_line "$WORK/disc_after_fail.txt" "join.ssid.result=-24"
wait_current_state "current.result=0" "$WORK/df_current.txt"
cat "$WORK/df_current.txt"
sleep 0.5
"$PROBE_BIN" current > "$WORK/df_current2.txt"
expect_line "$WORK/df_current2.txt" "current.result=0"
if grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback reconnected Profile One after the user disconnect" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "disconnect.after_failed_target.stayed=disconnected"

echo "-- disconnect during rollback stands and stops the wait"
"$PROBE_BIN" join whyfy-test-a > "$WORK/dr0.txt"
expect_line "$WORK/dr0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-a > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/disc_rollback.txt" &
JPID=$!
rollback_started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Failing' "$WF_MOCK_ACTIVATION_LOG" &&
       grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
        rollback_started=1
        break
    fi
    sleep 0.05
done
if [ "$rollback_started" -ne 1 ]; then
    echo "FAIL: rollback never started activating Profile One" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "disconnect.rollback.from=whyfy-test-a"
echo "disconnect.rollback.join=whyfy-test-fail"
mock_disconnect
taken_ms0=$(date +%s%3N)
wait "$JPID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
rm -f "$WF_MOCK_HANG_FILE"
cat "$WORK/disc_rollback.txt"
echo "disconnect.rollback.ms=$taken_ms"
expect_line "$WORK/disc_rollback.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 2000
wait_current_state "current.result=0" "$WORK/dr_current.txt"
cat "$WORK/dr_current.txt"
sleep 0.5
"$PROBE_BIN" current > "$WORK/dr_current2.txt"
expect_line "$WORK/dr_current2.txt" "current.result=0"
one_count=$(grep -c '^Profile One$' "$WF_MOCK_ACTIVATION_LOG" || true)
test "$one_count" -eq 1
echo "disconnect.rollback.stayed=disconnected"

echo "-- wrong-password and every real failure reason restore the old network"
for dev_reason in 4 7 8 9 10 11 53 5 15 16 17 1; do
    "$PROBE_BIN" join whyfy-test-a > "$WORK/fr0.txt"
    expect_line "$WORK/fr0.txt" "join.ssid.result=1"
    echo "$dev_reason 3" > "$WF_MOCK_FAIL_REASON_FILE"
    "$PROBE_BIN" join whyfy-test-fail > "$WORK/fail_reason.txt"
    expect_line "$WORK/fail_reason.txt" "join.ssid.result=-24"
    wait_current_state "current.ssid=whyfy-test-a" "$WORK/fr_current.txt"
    echo "rollback.device_reason_${dev_reason}="restored
done
rm -f "$WF_MOCK_FAIL_REASON_FILE"

echo "-- missing reasons count as a failed join and restore the old network"
"$PROBE_BIN" join whyfy-test-a > "$WORK/fr_missing0.txt"
expect_line "$WORK/fr_missing0.txt" "join.ssid.result=1"
echo "0 0" > "$WF_MOCK_FAIL_REASON_FILE"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/fail_missing.txt"
expect_line "$WORK/fail_missing.txt" "join.ssid.result=-24"
wait_current_state "current.ssid=whyfy-test-a" "$WORK/fr_missing_current.txt"
echo "rollback.missing_reason=restored"
rm -f "$WF_MOCK_FAIL_REASON_FILE"

echo "-- wrong-password sequence is replayed and Whyfy's own replacement uses no user reason"
"$PROBE_BIN" join whyfy-test-a > "$WORK/wp0.txt"
expect_line "$WORK/wp0.txt" "join.ssid.result=1"
: > "$WF_MOCK_SIGNAL_LOG"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/wp_fail.txt"
expect_line "$WORK/wp_fail.txt" "join.ssid.result=-24"
wait_current_state "current.ssid=whyfy-test-a" "$WORK/wp_current.txt"
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 60 8$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 120 7$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^active [^ ]+ 4 3$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 30 0$'
expect_no_user_reasons "$WF_MOCK_SIGNAL_LOG"
echo "rollback.wrong_password_sequence=replayed"

echo "-- target vanished sequence (SSID_NOT_FOUND 53) restores the old network"
echo vanish > "$WF_MOCK_FAIL_KIND_FILE"
"$PROBE_BIN" join whyfy-test-a > "$WORK/tv0.txt"
expect_line "$WORK/tv0.txt" "join.ssid.result=1"
: > "$WF_MOCK_SIGNAL_LOG"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/tv_fail.txt"
expect_line "$WORK/tv_fail.txt" "join.ssid.result=-24"
wait_current_state "current.ssid=whyfy-test-a" "$WORK/tv_current.txt"
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 120 53$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^active [^ ]+ 4 3$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 30 0$'
rm -f "$WF_MOCK_FAIL_KIND_FILE"
echo "rollback.target_vanished=restored"

echo "-- DHCP failure sequence (IP_CONFIG_UNAVAILABLE 5) restores the old network"
echo dhcp > "$WF_MOCK_FAIL_KIND_FILE"
"$PROBE_BIN" join whyfy-test-a > "$WORK/dh0.txt"
expect_line "$WORK/dh0.txt" "join.ssid.result=1"
: > "$WF_MOCK_SIGNAL_LOG"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/dh_fail.txt"
expect_line "$WORK/dh_fail.txt" "join.ssid.result=-24"
wait_current_state "current.ssid=whyfy-test-a" "$WORK/dh_current.txt"
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 70 0$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 120 5$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^active [^ ]+ 4 3$'
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 30 0$'
rm -f "$WF_MOCK_FAIL_KIND_FILE"
echo "rollback.dhcp_failure=restored"

echo "-- rollback waits for an 8 s reconnection and restores the old network"
"$PROBE_BIN" join whyfy-test-a > "$WORK/sr0.txt"
expect_line "$WORK/sr0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo 8000 > "$WF_MOCK_SUCCESS_DELAY_FILE"
t_start=$(date +%s%3N)
(
    "$PROBE_BIN" join whyfy-test-fail > "$WORK/slow_rollback.txt"
    date +%s%3N > "$WORK/slow_rollback_join_end_ms"
) &
JPID=$!
started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Failing' "$WF_MOCK_ACTIVATION_LOG"; then
        started=1
        break
    fi
    if ! kill -0 "$JPID" 2>/dev/null; then
        break
    fi
    sleep 0.05
done
if [ "$started" -ne 1 ]; then
    echo "FAIL: slow rollback join never started activating" >&2
    cat "$WORK/mock.log" >&2 || true
    exit 1
fi
restored_at_ms=0
for _ in $(seq 1 340); do
    "$PROBE_BIN" current > "$WORK/slow_rollback_current.txt"
    if grep -qxF 'current.ssid=whyfy-test-a' "$WORK/slow_rollback_current.txt"; then
        restored_at_ms=$(date +%s%3N)
        break
    fi
    sleep 0.05
done
cat "$WORK/slow_rollback_current.txt"
test "$restored_at_ms" -ne 0
restored_ms=$(( restored_at_ms - t_start ))
test "$restored_ms" -le 15000
wait "$JPID"
join_end_ms=$(cat "$WORK/slow_rollback_join_end_ms")
join_ms=$(( join_end_ms - t_start ))
cat "$WORK/slow_rollback.txt"
expect_line "$WORK/slow_rollback.txt" "join.ssid.result=-24"
echo "rollback.slow_restored_ms=$restored_ms"
echo "rollback.slow_join_ms=$join_ms"
# Both the join and the state poll have 100 ms polling quantisation; allow
# 500 ms ordering slack, far less than the ~2 s early return on the old 6 s
# rollback timeout.
if [ "$join_end_ms" -lt $((restored_at_ms - 500)) ]; then
    echo "FAIL: join returned before the old network was restored" >&2
    cat "$WORK/slow_rollback_current.txt" >&2
    exit 1
fi
"$PROBE_BIN" current > "$WORK/slow_rollback_after.txt"
expect_line "$WORK/slow_rollback_after.txt" "current.ssid=whyfy-test-a"
rm -f "$WF_MOCK_SUCCESS_DELAY_FILE"
echo "rollback.slow_reconnection=restored_within_15s"

echo "-- user reasons stop rollback (device USER_REQUESTED and active USER_DISCONNECTED)"
"$PROBE_BIN" join whyfy-test-a > "$WORK/ur0.txt"
expect_line "$WORK/ur0.txt" "join.ssid.result=1"
echo "7 2" > "$WF_MOCK_FAIL_REASON_FILE"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/ur_active.txt"
expect_line "$WORK/ur_active.txt" "join.ssid.result=-24"
wait_current_state "current.result=0" "$WORK/ur_active_current.txt"
if grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback overrode active USER_DISCONNECTED reason" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "user_reason.active_user_disconnected=stayed_disconnected"
rm -f "$WF_MOCK_FAIL_REASON_FILE"

"$PROBE_BIN" join whyfy-test-a > "$WORK/ur1.txt"
expect_line "$WORK/ur1.txt" "join.ssid.result=1"
echo "39 3" > "$WF_MOCK_FAIL_REASON_FILE"
: > "$WF_MOCK_ACTIVATION_LOG"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/ur_device.txt"
expect_line "$WORK/ur_device.txt" "join.ssid.result=-24"
wait_current_state "current.result=0" "$WORK/ur_device_current.txt"
if grep -qxF 'Profile One' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback overrode device USER_REQUESTED reason" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "user_reason.device_user_requested=stayed_disconnected"
rm -f "$WF_MOCK_FAIL_REASON_FILE"

echo "-- activation refused leaves the old network alone and emits no state change"
"$PROBE_BIN" join whyfy-test-a > "$WORK/ar0.txt"
expect_line "$WORK/ar0.txt" "join.ssid.result=1"
: > "$WF_MOCK_SIGNAL_LOG"
"$PROBE_BIN" join whyfy-test-denied > "$WORK/ar_denied.txt"
expect_line "$WORK/ar_denied.txt" "join.ssid.result=-23"
"$PROBE_BIN" current > "$WORK/ar_current.txt"
expect_line "$WORK/ar_current.txt" "current.ssid=whyfy-test-a"
if [ -s "$WF_MOCK_SIGNAL_LOG" ]; then
    echo "FAIL: refused activation changed device/active state" >&2
    cat "$WF_MOCK_SIGNAL_LOG" >&2
    exit 1
fi
echo "activation.refused=old_network_unchanged"

"$PROBE_BIN" join whyfy-test-b > "$WORK/pre_recovery.txt"
expect_line "$WORK/pre_recovery.txt" "join.ssid.result=1"

echo "-- recovery after NetworkManager restarts"
rm -f "$WORK/trigger-restart" "$WF_MOCK_READY"
"$PROBE_BIN" detect-current "$WORK/trigger-restart" - 5000 > "$WORK/detect_restart.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.ready=1$' "$WORK/detect_restart.txt" 2>/dev/null && break
    sleep 0.05
done
kill "$MOCK_PID" 2>/dev/null || true
wait "$MOCK_PID" 2>/dev/null || true
sleep 0.2
python3 "$HERE/nm_mock.py" > "$WORK/mock_restarted.log" 2>&1 &
MOCK_PID=$!
for _ in $(seq 1 100); do
    [ -f "$WF_MOCK_READY" ] && break
    sleep 0.05
done
touch "$WORK/trigger-restart"
wait "$DPID"
cat "$WORK/detect_restart.txt"
expect_line "$WORK/detect_restart.txt" "detect.current_ok=1"
expect_line "$WORK/detect_restart.txt" "detect.current_rc=0"
restart_ms=$(sed -n 's/^detect\.current_ms=//p' "$WORK/detect_restart.txt")
echo "restart.detect_ms=$restart_ms"
test "$restart_ms" -lt 2000

echo "-- hung NetworkManager expires cached connected state after about 30 s"
"$PROBE_BIN" join whyfy-test-b > "$WORK/jstale.txt"
cat "$WORK/jstale.txt"
expect_line "$WORK/jstale.txt" "join.ssid.result=1"
rm -f "$WORK/trigger-stale"
"$PROBE_BIN" stale "$WORK/trigger-stale" 40000 > "$WORK/stale.txt" &
SPID=$!
for _ in $(seq 1 200); do
    grep -q '^stale.ready=1$' "$WORK/stale.txt" 2>/dev/null && break
    sleep 0.05
done
echo 5000 > "$WF_MOCK_DELAY_FILE"
touch "$WORK/trigger-stale"
wait "$SPID"
cat "$WORK/stale.txt"
expect_line "$WORK/stale.txt" "stale.current_rc=-1"
expect_line "$WORK/stale.txt" "stale.power=-1"
expect_line "$WORK/stale.txt" "stale.iface_rc=-1"
expect_line "$WORK/stale.txt" "stale.preferred_count=0"
expect_line "$WORK/stale.txt" "stale.preferred_refresh=-1"
stale_ms=$(sed -n 's/^stale\.ms=//p' "$WORK/stale.txt")
echo "stale.ms=$stale_ms"
test "$stale_ms" -ge 28000
test "$stale_ms" -le 35000
echo 0 > "$WF_MOCK_DELAY_FILE"

echo "-- per-state idle cost: 20 s CPU and D-Bus limits"
kill "$MOCK_PID" 2>/dev/null || true
wait "$MOCK_PID" 2>/dev/null || true
rm -f "$WF_MOCK_READY" "$WF_MOCK_OFF_FILE" "$WF_MOCK_NO_ADAPTER_FILE" "$WF_MOCK_HANG_FILE"
echo 0 > "$WF_MOCK_DELAY_FILE"
echo 0 > "$WF_MOCK_SETTINGS_DELAY_FILE"
echo immediate > "$WF_MOCK_SCAN_CONTROL"
python3 "$HERE/nm_mock.py" > "$WORK/mock_states.log" 2>&1 &
MOCK_PID=$!
for _ in $(seq 1 100); do
    [ -f "$WF_MOCK_READY" ] && break
    sleep 0.05
done
test -f "$WF_MOCK_READY"

run_idle_state() {
    local name=$1
    local exp_rc=$2
    local exp_power=$3
    local seconds=$4
    local idle_file="$WORK/state_${name}.txt"
    local mon_file="$WORK/state_${name}.mon"
    dbus-monitor --address "$DBUS_ADDR" > "$mon_file" 2>/dev/null &
    local mon_pid=$!
    sleep 0.2
    timeout $((seconds + 10)) "$PROBE_BIN" idle "$seconds" > "$idle_file"
    sleep 0.2
    kill "$mon_pid" 2>/dev/null || true
    wait "$mon_pid" 2>/dev/null || true
    cat "$idle_file"
    expect_line "$idle_file" "idle.last_rc=${exp_rc}"
    expect_line "$idle_file" "idle.last_power=${exp_power}"
    local cpu sec calls cpu20 calls20
    cpu=$(sed -n 's/^idle\.cpu_ms=//p' "$idle_file")
    sec=$(sed -n 's/^idle\.seconds=//p' "$idle_file")
    calls=$(nm_call_count "$mon_file")
    cpu20=$(awk -v c="$cpu" -v s="$sec" 'BEGIN { printf "%.1f", c * 20.0 / s }')
    calls20=$(awk -v c="$calls" -v s="$sec" 'BEGIN { printf "%.1f", c * 20.0 / s }')
    echo "state.${name}.seconds=$sec"
    echo "state.${name}.cpu_ms_per_20s=$cpu20"
    echo "state.${name}.calls_per_20s=$calls20"
    if ! awk -v c="$cpu20" 'BEGIN { exit !(c <= 200.0) }'; then
        echo "FAIL: state ${name} CPU ${cpu20} ms per 20 s exceeds 200 ms limit" >&2
        exit 1
    fi
    if ! awk -v c="$calls20" 'BEGIN { exit !(c <= 25.0) }'; then
        echo "FAIL: state ${name} D-Bus calls ${calls20} per 20 s exceeds 25 limit" >&2
        exit 1
    fi
}

run_idle_state disconnected 0 1 20
"$PROBE_BIN" join whyfy-test-b > "$WORK/state_join_b.txt"
expect_line "$WORK/state_join_b.txt" "join.ssid.result=1"
run_idle_state connected 1 1 20
touch "$WF_MOCK_OFF_FILE"
sleep 0.5
run_idle_state wifi-off 0 0 20
rm -f "$WF_MOCK_OFF_FILE"
sleep 0.5
touch "$WF_MOCK_NO_ADAPTER_FILE"
sleep 0.5
run_idle_state no-adapter -1 -1 20
rm -f "$WF_MOCK_NO_ADAPTER_FILE"
sleep 0.5
kill "$MOCK_PID" 2>/dev/null || true
wait "$MOCK_PID" 2>/dev/null || true
run_idle_state nm-stopped -1 -1 20
rm -f "$WF_MOCK_READY"
python3 "$HERE/nm_mock.py" > "$WORK/mock_states2.log" 2>&1 &
MOCK_PID=$!
for _ in $(seq 1 100); do
    [ -f "$WF_MOCK_READY" ] && break
    sleep 0.05
done
test -f "$WF_MOCK_READY"
"$PROBE_BIN" join whyfy-test-b > "$WORK/state_join_b2.txt"
expect_line "$WORK/state_join_b2.txt" "join.ssid.result=1"
run_idle_state nm-returned 1 1 20

echo "-- NetworkManager hung past 30 s and after it returns"
rm -f "$WORK/idle_hung.ready"
"$PROBE_BIN" idle 85 "$WORK/idle_hung.ready" > "$WORK/idle_hung.txt" &
HUNG_PID=$!
for _ in $(seq 1 100); do
    [ -f "$WORK/idle_hung.ready" ] && break
    sleep 0.05
done
test -f "$WORK/idle_hung.ready"
echo 5000 > "$WF_MOCK_DELAY_FILE"
sleep 31
"$PROBE_BIN" current > "$WORK/hung_current.txt"
cat "$WORK/hung_current.txt"
expect_line "$WORK/hung_current.txt" "current.result=-1"
dbus-monitor --address "$DBUS_ADDR" > "$WORK/state_hung.mon" 2>/dev/null &
MON_PID=$!
sleep 0.2
cpu0=$(proc_cpu_ms "$HUNG_PID")
sleep 20
cpu1=$(proc_cpu_ms "$HUNG_PID")
kill "$MON_PID" 2>/dev/null || true
wait "$MON_PID" 2>/dev/null || true
hung_cpu=$((cpu1 - cpu0))
hung_calls=$(nm_call_count "$WORK/state_hung.mon")
echo "state.nm-hung.cpu_ms_per_20s=$hung_cpu"
echo "state.nm-hung.calls_per_20s=$hung_calls"
if [ "$hung_cpu" -gt 200 ]; then
    echo "FAIL: state nm-hung CPU ${hung_cpu} ms per 20 s exceeds 200 ms limit" >&2
    exit 1
fi
if [ "$hung_calls" -gt 25 ]; then
    echo "FAIL: state nm-hung D-Bus calls ${hung_calls} per 20 s exceeds 25 limit" >&2
    exit 1
fi
echo 0 > "$WF_MOCK_DELAY_FILE"
recovered=0
for _ in $(seq 1 60); do
    sleep 0.5
    "$PROBE_BIN" current > "$WORK/hung_returned.txt" || true
    if grep -qxF 'current.ssid=whyfy-test-b' "$WORK/hung_returned.txt"; then
        recovered=1
        break
    fi
done
cat "$WORK/hung_returned.txt"
test "$recovered" -eq 1
sleep 1
dbus-monitor --address "$DBUS_ADDR" > "$WORK/state_returned.mon" 2>/dev/null &
MON_PID=$!
sleep 0.2
cpu0=$(proc_cpu_ms "$HUNG_PID")
sleep 20
cpu1=$(proc_cpu_ms "$HUNG_PID")
kill "$MON_PID" 2>/dev/null || true
wait "$MON_PID" 2>/dev/null || true
ret_cpu=$((cpu1 - cpu0))
ret_calls=$(nm_call_count "$WORK/state_returned.mon")
echo "state.nm-returned-after-hang.cpu_ms_per_20s=$ret_cpu"
echo "state.nm-returned-after-hang.calls_per_20s=$ret_calls"
if [ "$ret_cpu" -gt 200 ]; then
    echo "FAIL: state nm-returned-after-hang CPU ${ret_cpu} ms per 20 s exceeds 200 ms limit" >&2
    exit 1
fi
if [ "$ret_calls" -gt 25 ]; then
    echo "FAIL: state nm-returned-after-hang D-Bus calls ${ret_calls} per 20 s exceeds 25 limit" >&2
    exit 1
fi
wait "$HUNG_PID"
cat "$WORK/idle_hung.txt"
expect_line "$WORK/idle_hung.txt" "idle.last_rc=1"
expect_line "$WORK/idle_hung.txt" "idle.last_power=1"

echo "-- dynamic changes: radio, disconnect, roaming and adapter changes within about a second"
"$PROBE_BIN" join whyfy-test-b > "$WORK/dyn0.txt"
expect_line "$WORK/dyn0.txt" "join.ssid.result=1"
rm -f "$WORK/trigger-dyn"
"$PROBE_BIN" detect-power "$WORK/trigger-dyn" 0 4000 > "$WORK/dyn_off.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.power_ready=1$' "$WORK/dyn_off.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-dyn"
touch "$WF_MOCK_OFF_FILE"
wait "$DPID"
cat "$WORK/dyn_off.txt"
expect_line "$WORK/dyn_off.txt" "detect.power_ok=1"
off_ms=$(sed -n 's/^detect\.power_ms=//p' "$WORK/dyn_off.txt")
echo "detect.radio_off_ms=$off_ms"
test "$off_ms" -lt 1500
rm -f "$WORK/trigger-dyn"
"$PROBE_BIN" detect-power "$WORK/trigger-dyn" 1 4000 > "$WORK/dyn_on.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.power_ready=1$' "$WORK/dyn_on.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-dyn"
rm -f "$WF_MOCK_OFF_FILE"
wait "$DPID"
cat "$WORK/dyn_on.txt"
expect_line "$WORK/dyn_on.txt" "detect.power_ok=1"
on_ms=$(sed -n 's/^detect\.power_ms=//p' "$WORK/dyn_on.txt")
echo "detect.radio_on_ms=$on_ms"
test "$on_ms" -lt 1500
"$PROBE_BIN" current > "$WORK/dyn_after_on.txt"
expect_line "$WORK/dyn_after_on.txt" "current.ssid=whyfy-test-b"

rm -f "$WORK/trigger-dyn"
"$PROBE_BIN" detect-current "$WORK/trigger-dyn" - 4000 > "$WORK/dyn_disc.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.ready=1$' "$WORK/dyn_disc.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-dyn"
python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
dev = bus.get_object("org.freedesktop.NetworkManager",
                     "/org/freedesktop/NetworkManager/Devices/0")
dev.Disconnect(dbus_interface="org.freedesktop.NetworkManager.Device")
PY
wait "$DPID"
cat "$WORK/dyn_disc.txt"
expect_line "$WORK/dyn_disc.txt" "detect.current_ok=1"
expect_line "$WORK/dyn_disc.txt" "detect.current_rc=0"
disc_ms=$(sed -n 's/^detect\.current_ms=//p' "$WORK/dyn_disc.txt")
echo "detect.disconnect_ms=$disc_ms"
test "$disc_ms" -lt 1500

"$PROBE_BIN" join whyfy-test-a > "$WORK/dyn_a.txt"
expect_line "$WORK/dyn_a.txt" "join.ssid.result=1"
rm -f "$WORK/trigger-dyn"
"$PROBE_BIN" detect-bssid "$WORK/trigger-dyn" "02:00:00:00:00:03" 4000 > "$WORK/dyn_roam.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.bssid_ready=1$' "$WORK/dyn_roam.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-dyn"
python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.SetActiveAccessPoint(
    dbus.ObjectPath("/org/freedesktop/NetworkManager/AccessPoint/2"),
    dbus_interface="org.whyfy.Mock")
PY
wait "$DPID"
cat "$WORK/dyn_roam.txt"
expect_line "$WORK/dyn_roam.txt" "detect.bssid_ok=1"
roam_ms=$(sed -n 's/^detect\.bssid_ms=//p' "$WORK/dyn_roam.txt")
echo "detect.roam_ms=$roam_ms"
test "$roam_ms" -lt 1500
"$PROBE_BIN" current > "$WORK/dyn_roam_current.txt"
expect_line "$WORK/dyn_roam_current.txt" "current.bssid=02:00:00:00:00:03"

rm -f "$WORK/trigger-dyn"
"$PROBE_BIN" detect-power "$WORK/trigger-dyn" -1 4000 > "$WORK/dyn_remove.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.power_ready=1$' "$WORK/dyn_remove.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-dyn"
touch "$WF_MOCK_NO_ADAPTER_FILE"
wait "$DPID"
cat "$WORK/dyn_remove.txt"
expect_line "$WORK/dyn_remove.txt" "detect.power_ok=1"
remove_ms=$(sed -n 's/^detect\.power_ms=//p' "$WORK/dyn_remove.txt")
echo "detect.adapter_removed_ms=$remove_ms"
test "$remove_ms" -lt 1500
rm -f "$WORK/trigger-dyn"
"$PROBE_BIN" detect-power "$WORK/trigger-dyn" 1 4000 > "$WORK/dyn_add.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.power_ready=1$' "$WORK/dyn_add.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-dyn"
rm -f "$WF_MOCK_NO_ADAPTER_FILE"
wait "$DPID"
cat "$WORK/dyn_add.txt"
expect_line "$WORK/dyn_add.txt" "detect.power_ok=1"
add_ms=$(sed -n 's/^detect\.power_ms=//p' "$WORK/dyn_add.txt")
echo "detect.adapter_added_ms=$add_ms"
test "$add_ms" -lt 1500
"$PROBE_BIN" current > "$WORK/dyn_after_add.txt"
expect_line "$WORK/dyn_after_add.txt" "current.ssid=whyfy-test-a"

echo "-- missed signal while the device is changing refreshes within about a second"
python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.SetSilentDeviceState(dbus.UInt32(50), dbus.ObjectPath("/"),
                        dbus_interface="org.whyfy.Mock")
PY
rm -f "$WORK/trigger-changing"
"$PROBE_BIN" detect-current "$WORK/trigger-changing" whyfy-test-a 4000 > "$WORK/changing_detect.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.ready=1$' "$WORK/changing_detect.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-changing"
python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.SetSilentDeviceState(dbus.UInt32(100),
                        dbus.ObjectPath("/org/freedesktop/NetworkManager/AccessPoint/0"),
                        dbus_interface="org.whyfy.Mock")
PY
wait "$DPID"
cat "$WORK/changing_detect.txt"
expect_line "$WORK/changing_detect.txt" "detect.current_ok=1"
expect_line "$WORK/changing_detect.txt" "detect.current_ssid=whyfy-test-a"
changing_ms=$(sed -n 's/^detect\.current_ms=//p' "$WORK/changing_detect.txt")
echo "detect.changing_state_ms=$changing_ms"
test "$changing_ms" -lt 2000

echo "-- scan deadline: slow start plus hanging RequestScan stays in one absolute 12 s budget"
sleep 2.3
echo immediate > "$WF_MOCK_SCAN_CONTROL"
echo 1000 > "$WF_MOCK_DELAY_FILE"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_slow_start.txt"
cat "$WORK/scan_slow_start.txt"
expect_line "$WORK/scan_slow_start.txt" "scan.result=-3"
slow_scan_ms=$(( $(date +%s%3N) - t0 ))
echo "scan.slow_start_ms=$slow_scan_ms"
test "$slow_scan_ms" -lt 14500
echo 0 > "$WF_MOCK_DELAY_FILE"
sleep 1.5

echo "-- scan deadline: hanging RequestScan still finishes within the absolute deadline"
sleep 2.3
echo never > "$WF_MOCK_SCAN_CONTROL"
echo 15000 > "$WF_MOCK_REQUEST_SCAN_DELAY_FILE"
t0=$(date +%s%3N)
"$PROBE_BIN" scan > "$WORK/scan_hang_request.txt"
cat "$WORK/scan_hang_request.txt"
expect_line "$WORK/scan_hang_request.txt" "scan.result=-3"
hang_req_ms=$(( $(date +%s%3N) - t0 ))
echo "scan.request_hang_ms=$hang_req_ms"
test "$hang_req_ms" -lt 14500
echo 0 > "$WF_MOCK_REQUEST_SCAN_DELAY_FILE"
echo immediate > "$WF_MOCK_SCAN_CONTROL"

echo "-- Whyfy's own 12 s timeout with device in CONFIG or IP_CONFIG and no reason restores old"
start_fresh_mock timeout
"$PROBE_BIN" join whyfy-test-b > "$WORK/to0.txt"
expect_line "$WORK/to0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
: > "$WF_MOCK_SIGNAL_LOG"
printf 'whyfy-test-fail\n50\n' > "$WF_MOCK_HANG_FILE"
t0=$(date +%s%3N)
"$PROBE_BIN" join whyfy-test-fail > "$WORK/to_config.txt"
elapsed=$(( $(date +%s%3N) - t0 ))
cat "$WORK/to_config.txt"
echo "timeout.config_ms=$elapsed"
expect_line "$WORK/to_config.txt" "join.ssid.result=-14"
test "$elapsed" -ge 11500
test "$elapsed" -lt 15000
wait_current_state "current.ssid=whyfy-test-b" "$WORK/to_config_current.txt"
expect_no_user_reasons "$WF_MOCK_SIGNAL_LOG"
echo "timeout.config_reason_empty=restored"

: > "$WF_MOCK_ACTIVATION_LOG"
: > "$WF_MOCK_SIGNAL_LOG"
printf 'whyfy-test-fail\n70\n' > "$WF_MOCK_HANG_FILE"
t0=$(date +%s%3N)
"$PROBE_BIN" join whyfy-test-fail > "$WORK/to_ipconfig.txt"
elapsed=$(( $(date +%s%3N) - t0 ))
cat "$WORK/to_ipconfig.txt"
echo "timeout.ip_config_ms=$elapsed"
expect_line "$WORK/to_ipconfig.txt" "join.ssid.result=-14"
test "$elapsed" -ge 11500
test "$elapsed" -lt 15000
wait_current_state "current.ssid=whyfy-test-b" "$WORK/to_ipconfig_current.txt"
expect_regex "$WF_MOCK_SIGNAL_LOG" '^device [^ ]+ 70 0$'
if grep -Eq '^device [^ ]+ 120 ' "$WF_MOCK_SIGNAL_LOG"; then
    echo "FAIL: IP_CONFIG timeout should have no FAILED reason" >&2
    cat "$WF_MOCK_SIGNAL_LOG" >&2
    exit 1
fi
expect_no_user_reasons "$WF_MOCK_SIGNAL_LOG"
echo "timeout.ip_config_reason_empty=restored"
rm -f "$WF_MOCK_HANG_FILE"

echo "-- radio switched off during activation does not roll back"
start_fresh_mock radio_off
"$PROBE_BIN" join whyfy-test-b > "$WORK/rowoff0.txt"
expect_line "$WORK/rowoff0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-fail > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/rowoff_join.txt" &
JPID=$!
started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Failing' "$WF_MOCK_ACTIVATION_LOG"; then
        started=1
        break
    fi
    sleep 0.05
done
test "$started" -eq 1
touch "$WF_MOCK_OFF_FILE"
wait "$JPID"
cat "$WORK/rowoff_join.txt"
expect_line "$WORK/rowoff_join.txt" "join.ssid.result=-2"
if grep -qxF 'Profile Two' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback ran after Wi-Fi was switched off" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "radio_off.during_activation=no_rollback"
rm -f "$WF_MOCK_OFF_FILE" "$WF_MOCK_HANG_FILE"

echo "-- adapter removed during activation does not roll back"
start_fresh_mock adapter_removed
"$PROBE_BIN" join whyfy-test-b > "$WORK/rm0.txt"
expect_line "$WORK/rm0.txt" "join.ssid.result=1"
: > "$WF_MOCK_ACTIVATION_LOG"
echo whyfy-test-fail > "$WF_MOCK_HANG_FILE"
"$PROBE_BIN" join whyfy-test-fail > "$WORK/removed_join.txt" &
JPID=$!
started=0
for _ in $(seq 1 200); do
    if grep -qxF 'Profile Failing' "$WF_MOCK_ACTIVATION_LOG"; then
        started=1
        break
    fi
    sleep 0.05
done
test "$started" -eq 1
touch "$WF_MOCK_NO_ADAPTER_FILE"
wait "$JPID"
cat "$WORK/removed_join.txt"
expect_line "$WORK/removed_join.txt" "join.ssid.result=-1"
if grep -qxF 'Profile Two' "$WF_MOCK_ACTIVATION_LOG"; then
    echo "FAIL: rollback ran after the adapter was removed" >&2
    cat "$WF_MOCK_ACTIVATION_LOG" >&2
    exit 1
fi
echo "adapter_removed.during_activation=no_rollback"
rm -f "$WF_MOCK_NO_ADAPTER_FILE" "$WF_MOCK_HANG_FILE"

echo "-- CLI --scan during an 8 s join is answered before its 20 s timeout"
start_fresh_mock cli_scan
echo 8000 > "$WF_MOCK_SUCCESS_DELAY_FILE"
bash "$HERE/app_join_scan_check.sh" "$WHYFY_BIN" "$WORK"
rm -f "$WF_MOCK_SUCCESS_DELAY_FILE"

echo "-- device stuck in CONFIG has bounded refresh calls (growing interval, max 20 s)"
start_fresh_mock stuck_changing
python3 - "$DBUS_ADDR" <<'PY'
import dbus
import sys
bus = dbus.bus.BusConnection(sys.argv[1])
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
nm.SetSilentDeviceState(dbus.UInt32(50), dbus.ObjectPath("/"),
                        dbus_interface="org.whyfy.Mock")
nm.SetActiveAccessPoint(dbus.ObjectPath("/org/freedesktop/NetworkManager/AccessPoint/0"),
                        dbus_interface="org.whyfy.Mock")
PY
sleep 1.2
run_idle_state stuck-changing 0 1 20

echo "MOCKED NetworkManager D-Bus proof passed"
