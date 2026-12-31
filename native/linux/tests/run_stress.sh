#!/usr/bin/env bash
# Concurrent stress proof for the Linux Wi-Fi backend: joins, scans, snapshot
# reads, profile changes, activation changes, roaming and radio toggles run
# together against nm_mock.py. Used with ASan/UBSan and TSan probe builds.
set -euo pipefail

PROBE_BIN=$1
SECS=${2:-60}
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-stress-XXXXXX")"
MOCK_PID=""
DBUS_PID=""
DRIVER_PID=""

cleanup() {
    if [ -n "${DRIVER_PID}" ] && kill -0 "$DRIVER_PID" 2>/dev/null; then
        kill "$DRIVER_PID" 2>/dev/null || true
        wait "$DRIVER_PID" 2>/dev/null || true
    fi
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

echo "== Linux Wi-Fi stress (${SECS}s, mock NetworkManager) =="
dbus-daemon --session --fork --print-address=1 --print-pid=1 > "$WORK/dbus.info"
DBUS_ADDR="$(sed -n '1p' "$WORK/dbus.info")"
DBUS_PID="$(sed -n '2p' "$WORK/dbus.info")"
test -n "$DBUS_ADDR"
test -n "$DBUS_PID"

export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_ADDR"
export WF_MOCK_READY="$WORK/mock.ready"
export WF_MOCK_ACTIVATION_LOG="$WORK/activations.log"
export WF_MOCK_SCAN_CONTROL="$WORK/mock-scan"
export WF_MOCK_OFF_FILE="$WORK/wifi-off"
export WF_MOCK_DELAY_FILE="$WORK/mock-delay"
export WF_MOCK_SETTINGS_DELAY_FILE="$WORK/mock-settings-delay"
export WF_MOCK_ACTIVATE_DELAY_FILE="$WORK/mock-activate-delay"
export WF_MOCK_AP_C=1
echo immediate > "$WF_MOCK_SCAN_CONTROL"
echo 0 > "$WF_MOCK_DELAY_FILE"
echo 0 > "$WF_MOCK_SETTINGS_DELAY_FILE"
echo 0 > "$WF_MOCK_ACTIVATE_DELAY_FILE"
: > "$WF_MOCK_ACTIVATION_LOG"

python3 "$HERE/nm_mock.py" > "$WORK/mock.log" 2>&1 &
MOCK_PID=$!
for _ in $(seq 1 100); do
    [ -f "$WF_MOCK_READY" ] && break
    sleep 0.1
done
test -f "$WF_MOCK_READY"

python3 - "$DBUS_ADDR" "$SECS" <<'PY' > "$WORK/driver.log" 2>&1 &
import dbus
import os
import random
import sys
import time

address = sys.argv[1]
duration = float(sys.argv[2])
bus = dbus.bus.BusConnection(address)
nm = bus.get_object("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager")
settings = bus.get_object("org.freedesktop.NetworkManager",
                          "/org/freedesktop/NetworkManager/Settings")
dev = bus.get_object("org.freedesktop.NetworkManager",
                     "/org/freedesktop/NetworkManager/Devices/0")
off_file = os.environ.get("WF_MOCK_OFF_FILE", "")
base_profiles = [
    "/org/freedesktop/NetworkManager/Settings/0",
    "/org/freedesktop/NetworkManager/Settings/2",
    "/org/freedesktop/NetworkManager/Settings/4",
    "/org/freedesktop/NetworkManager/Settings/5",
]
added = []
counter = 0
step = 0
end = time.time() + duration
while time.time() < end:
    step += 1
    try:
        if step % 5 == 0:
            nm.ActivateConnection(
                dbus.ObjectPath(random.choice(base_profiles)),
                dbus.ObjectPath("/org/freedesktop/NetworkManager/Devices/0"),
                dbus.ObjectPath("/"),
                dbus_interface="org.freedesktop.NetworkManager")
        if step % 9 == 0:
            dev.Disconnect(dbus_interface="org.freedesktop.NetworkManager.Device")
        if step % 7 == 0:
            nm.SetActiveAccessPoint(
                dbus.ObjectPath("/org/freedesktop/NetworkManager/AccessPoint/%d" %
                                random.choice([0, 2])),
                dbus_interface="org.whyfy.Mock")
        if step % 4 == 0:
            if added:
                old = added.pop(0)
                try:
                    conn = bus.get_object("org.freedesktop.NetworkManager", old)
                    conn.Delete(
                        dbus_interface="org.freedesktop.NetworkManager.Settings.Connection")
                except Exception:
                    pass
            else:
                counter += 1
                try:
                    conn_settings = dbus.Dictionary({
                        "connection": dbus.Dictionary({
                            "id": dbus.String("Stress %d" % counter),
                            "type": dbus.String("802-11-wireless"),
                            "interface-name": dbus.String("wlan-mock0"),
                        }, signature="sv"),
                        "802-11-wireless": dbus.Dictionary({
                            "ssid": dbus.Array(
                                [dbus.Byte(b) for b in
                                 ("stress-%d" % counter).encode("utf-8")],
                                signature="y"),
                            "mode": dbus.String("infrastructure"),
                        }, signature="sv"),
                    }, signature="sa{sv}")
                    new_path = settings.AddConnection(
                        conn_settings,
                        dbus_interface="org.freedesktop.NetworkManager.Settings")
                    added.append(str(new_path))
                except Exception:
                    pass
        if step % 6 == 0 and off_file:
            if os.path.exists(off_file):
                os.unlink(off_file)
            else:
                with open(off_file, "w", encoding="utf-8") as f:
                    f.write("off\n")
        if step % 8 == 0 and added:
            try:
                conn = bus.get_object("org.freedesktop.NetworkManager", added[0])
                conn.Update(
                    dbus.Dictionary({
                        "802-11-wireless": dbus.Dictionary({
                            "ssid": dbus.Array(
                                [dbus.Byte(b) for b in
                                 ("stress-updated-%d" % step).encode("utf-8")],
                                signature="y"),
                        }, signature="sv"),
                    }, signature="sa{sv}"),
                    dbus_interface="org.freedesktop.NetworkManager.Settings.Connection")
            except Exception:
                pass
    except Exception:
        pass
    time.sleep(random.uniform(0.05, 0.2))
if off_file and os.path.exists(off_file):
    try:
        os.unlink(off_file)
    except OSError:
        pass
PY
DRIVER_PID=$!

"$PROBE_BIN" stress "$SECS" > "$WORK/probe.out"
cat "$WORK/probe.out"
wait "$DRIVER_PID"
DRIVER_PID=""
grep -qxF 'stress.done=1' "$WORK/probe.out"
echo "stress passed (${SECS}s)"
