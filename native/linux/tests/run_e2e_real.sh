#!/usr/bin/env bash
# Real simulated-radio proof on Ubuntu: mac80211_hwsim + two hostapd APs +
# NetworkManager with saved connections + the actual Whyfy binary and probe.
# Run as root from the CI job after `modprobe mac80211_hwsim radios=3`.
set -euo pipefail

WHYFY_BIN=$1
PROBE_BIN=$2
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mktemp -d /tmp/whyfy-real-XXXXXX)"
NM_PID=""
HOSTAPD_A_PID=""
HOSTAPD_B_PID=""
HOSTAPD_C_PID=""

cleanup() {
    if [ -f "$WORK/hostapd-a.pid" ]; then
        kill "$(cat "$WORK/hostapd-a.pid")" 2>/dev/null || true
    fi
    if [ -f "$WORK/hostapd-b.pid" ]; then
        kill "$(cat "$WORK/hostapd-b.pid")" 2>/dev/null || true
    fi
    if [ -f "$WORK/hostapd-c.pid" ]; then
        kill "$(cat "$WORK/hostapd-c.pid")" 2>/dev/null || true
    fi
    if [ -n "$NM_PID" ] && kill -0 "$NM_PID" 2>/dev/null; then
        kill "$NM_PID" 2>/dev/null || true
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

wait_current_state() {
    local want=$1
    local file=$2
    local matched=0
    for _ in $(seq 1 100); do
        "$PROBE_BIN" current > "$file"
        if grep -qxF -- "$want" "$file"; then
            matched=1
            break
        fi
        sleep 0.1
    done
    test "$matched" -eq 1
}

start_signal_log() {
    local name=$1
    rm -f "$WORK/sig_${name}.log"
    dbus-monitor --system "type='signal',member='StateChanged'" \
        > "$WORK/sig_${name}.log" 2>/dev/null &
    echo $! > "$WORK/sig_${name}.pid"
    sleep 0.05
}

stop_signal_log() {
    local name=$1
    local pid
    pid=$(cat "$WORK/sig_${name}.pid" 2>/dev/null || true)
    if [ -n "$pid" ]; then
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    fi
    python3 - "$WORK/sig_${name}.log" "$name" <<'PY'
import re
import sys
path, name = sys.argv[1], sys.argv[2]
lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
blocks = []
cur = None
for line in lines:
    if line.startswith("signal "):
        if cur is not None:
            blocks.append(cur)
        cur = {"header": line, "args": []}
    elif cur is not None:
        m = re.match(r"\s+uint32 (\d+)\s*$", line)
        if m:
            cur["args"].append(int(m.group(1)))
if cur is not None:
    blocks.append(cur)
events = []
for b in blocks:
    h = b["header"]
    mt = re.search(r"time=([0-9.]+)", h)
    t_ms = int(round(float(mt.group(1)) * 1000)) if mt else 0
    mp = re.search(r"path=([^;]+)", h)
    mi = re.search(r"interface=([^;]+)", h)
    p = mp.group(1) if mp else "?"
    ifc = mi.group(1) if mi else "?"
    tail = p.rsplit("/", 1)[-1]
    if ifc.endswith(".Device") and len(b["args"]) >= 3:
        events.append((t_ms, "signal.%s device state=%d old=%d reason=%d path=%s" %
                       (name, b["args"][0], b["args"][1], b["args"][2], tail)))
    elif ifc.endswith(".Connection.Active") and len(b["args"]) >= 2:
        events.append((t_ms, "signal.%s active state=%d reason=%d path=%s" %
                       (name, b["args"][0], b["args"][1], tail)))
events.sort()
if not events:
    print("signal.%s none=1" % name)
else:
    base = events[0][0]
    for t_ms, line in events:
        print("%s t_ms=%d" % (line, t_ms - base))
PY
}

dump_net_state() {
    {
        echo "--- nmcli device status"
        nmcli -t device status 2>&1 || true
        echo "--- nmcli active connections"
        nmcli -t connection show --active 2>&1 || true
        echo "--- nmcli device show ${CLIENT:-}"
        if [ -n "${CLIENT:-}" ]; then
            nmcli device show "$CLIENT" 2>&1 || true
            iw dev "$CLIENT" link 2>&1 || true
            iw dev "$CLIENT" info 2>&1 || true
        fi
        echo "--- NetworkManager journal"
        journalctl -u NetworkManager --no-pager -n 100 2>&1 || true
        echo "--- NetworkManager direct log"
        tail -100 "$WORK/nm.log" 2>&1 || true
    } >&2
}

echo "== REAL simulated-radio proof (mac80211_hwsim + hostapd + NetworkManager) =="

mapfile -t WLANS < <(
    for d in /sys/class/net/*; do
        if [ -e "$d/phy80211" ]; then
            basename "$d"
        fi
    done | sort -V
)
if [ "${#WLANS[@]}" -lt 4 ]; then
    echo "FAIL: expected at least 4 hwsim wlan interfaces, got: ${WLANS[*]:-none}" >&2
    iw dev >&2 || true
    exit 1
fi
AP_A="${WLANS[0]}"
AP_B="${WLANS[1]}"
AP_C="${WLANS[2]}"
CLIENT="${WLANS[3]}"
echo "interfaces: AP_A=$AP_A AP_B=$AP_B AP_C=$AP_C CLIENT=$CLIENT"

systemctl stop NetworkManager.service wpa_supplicant.service 2>/dev/null || true
pkill -x NetworkManager 2>/dev/null || true
pkill -x wpa_supplicant 2>/dev/null || true
pkill -x hostapd 2>/dev/null || true
sleep 1
rfkill unblock wifi 2>/dev/null || true

cat > "$WORK/hostapd-a.conf" <<EOF
interface=${AP_A}
driver=nl80211
ctrl_interface=/run/whyfy-hostapd-a
ssid=whyfy-test-a
hw_mode=g
channel=1
country_code=US
ieee80211n=0
wpa=2
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
wpa_passphrase=whyfy-test-pass-a
auth_algs=1
ignore_broadcast_ssid=0
disassoc_low_ack=0
skip_inactivity_poll=1
EOF
cat > "$WORK/hostapd-b.conf" <<EOF
interface=${AP_B}
driver=nl80211
ctrl_interface=/run/whyfy-hostapd-b
ssid=whyfy-test-b
hw_mode=g
channel=6
country_code=US
ieee80211n=0
wpa=2
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
wpa_passphrase=whyfy-test-pass-b
auth_algs=1
ignore_broadcast_ssid=0
disassoc_low_ack=0
skip_inactivity_poll=1
EOF
cat > "$WORK/hostapd-c.conf" <<EOF
interface=${AP_C}
driver=nl80211
ctrl_interface=/run/whyfy-hostapd-c
ssid=whyfy-test-c
hw_mode=g
channel=11
country_code=US
ieee80211n=0
wpa=2
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
wpa_passphrase=whyfy-test-pass-c
auth_algs=1
ignore_broadcast_ssid=0
disassoc_low_ack=0
skip_inactivity_poll=1
EOF
mkdir -p /run/whyfy-hostapd-a /run/whyfy-hostapd-b /run/whyfy-hostapd-c

hostapd -B -P "$WORK/hostapd-a.pid" "$WORK/hostapd-a.conf" > "$WORK/hostapd-a.log" 2>&1
hostapd -B -P "$WORK/hostapd-b.pid" "$WORK/hostapd-b.conf" > "$WORK/hostapd-b.log" 2>&1
hostapd -B -P "$WORK/hostapd-c.pid" "$WORK/hostapd-c.conf" > "$WORK/hostapd-c.log" 2>&1
sleep 2
if [ ! -f "$WORK/hostapd-a.pid" ] || ! kill -0 "$(cat "$WORK/hostapd-a.pid")" 2>/dev/null; then
    echo "FAIL: hostapd A did not start" >&2
    cat "$WORK/hostapd-a.log" >&2 || true
    exit 1
fi
if [ ! -f "$WORK/hostapd-b.pid" ] || ! kill -0 "$(cat "$WORK/hostapd-b.pid")" 2>/dev/null; then
    echo "FAIL: hostapd B did not start" >&2
    cat "$WORK/hostapd-b.log" >&2 || true
    exit 1
fi
if [ ! -f "$WORK/hostapd-c.pid" ] || ! kill -0 "$(cat "$WORK/hostapd-c.pid")" 2>/dev/null; then
    echo "FAIL: hostapd C did not start" >&2
    cat "$WORK/hostapd-c.log" >&2 || true
    exit 1
fi
echo "hostapd A/B/C started on $AP_A/$AP_B/$AP_C"

# Set distinct simulated receive levels per AP radio. mac80211_hwsim reports
# rx_status.signal = radio rx_rssi + interface txpower.
if [ ! -d /sys/kernel/debug/ieee80211 ]; then
    mount -t debugfs none /sys/kernel/debug 2>/dev/null || true
fi
PHY_A="$(basename "$(readlink -f "/sys/class/net/${AP_A}/phy80211")")"
PHY_B="$(basename "$(readlink -f "/sys/class/net/${AP_B}/phy80211")")"
PHY_C="$(basename "$(readlink -f "/sys/class/net/${AP_C}/phy80211")")"
RX_A="/sys/kernel/debug/ieee80211/${PHY_A}/hwsim/rx_rssi"
RX_B="/sys/kernel/debug/ieee80211/${PHY_B}/hwsim/rx_rssi"
RX_C="/sys/kernel/debug/ieee80211/${PHY_C}/hwsim/rx_rssi"
if [ -w "$RX_A" ] && [ -w "$RX_B" ] && [ -w "$RX_C" ]; then
    # hwsim's debugfs parser reads an unsigned 64-bit value and casts to int.
    python3 - "$RX_A" -70 "$RX_B" -95 "$RX_C" -85 <<'PY'
import sys
for path, value in zip(sys.argv[1::2], sys.argv[2::2]):
    with open(path, "w", encoding="ascii") as f:
        f.write(str(int(value) % (1 << 64)))
PY
    echo "hwsim rx_rssi: A=-70 B=-95 C=-85 ($RX_A, $RX_B, $RX_C)"
else
    echo "FAIL: hwsim rx_rssi debugfs not writable ($RX_A, $RX_B, $RX_C)" >&2
    ls -l "/sys/kernel/debug/ieee80211/${PHY_A}/hwsim/" >&2 || true
    exit 1
fi

cat > /etc/NetworkManager/conf.d/90-whyfy-e2e.conf <<EOF
[main]
plugins=keyfile
[connection]
802-1x.auth-timeout=10
[device]
wifi.scan-rand-mac-address=no
wifi.backend=wpa_supplicant
[keyfile]
unmanaged-devices=interface-name:${AP_A};interface-name:${AP_B};interface-name:${AP_C}
EOF
mkdir -p /run/NetworkManager /var/lib/NetworkManager
systemctl unmask NetworkManager.service 2>/dev/null || true
systemctl restart NetworkManager.service 2>/dev/null || true
sleep 2
if ! pgrep -x NetworkManager >/dev/null 2>&1; then
    NetworkManager --no-daemon --log-level=INFO > "$WORK/nm.log" 2>&1 &
    NM_PID=$!
fi
nm_ready=0
for _ in $(seq 1 60); do
    if nmcli general status >/dev/null 2>&1; then
        nm_ready=1
        break
    fi
    sleep 1
done
if [ "$nm_ready" -ne 1 ]; then
    echo "FAIL: NetworkManager did not start" >&2
    cat "$WORK/nm.log" >&2 || true
    exit 1
fi
nmcli radio wifi on >/dev/null 2>&1 || true

# Wait for the client radio to be managed and disconnected.
client_ready=0
for _ in $(seq 1 30); do
    state="$(nmcli -t -f DEVICE,STATE device status 2>/dev/null | awk -F: -v d="$CLIENT" '$1==d {print $2}')"
    if [ "$state" = "disconnected" ]; then
        client_ready=1
        break
    fi
    sleep 1
done
if [ "$client_ready" -ne 1 ]; then
    echo "FAIL: $CLIENT was not managed as disconnected" >&2
    nmcli device status >&2 || true
    cat "$WORK/nm.log" >&2 || true
    exit 1
fi

for name in "Profile One" "Profile Two" "Profile Three" "Profile Missing"; do
    nmcli connection delete "$name" >/dev/null 2>&1 || true
done
nmcli connection add type wifi ifname "$CLIENT" con-name "Profile One" ssid "whyfy-test-a" \
    wifi-sec.key-mgmt wpa-psk wifi-sec.psk "whyfy-test-pass-a" \
    ipv4.method manual ipv4.addresses 10.43.0.2/24 ipv6.method disabled \
    connection.autoconnect no >/dev/null
nmcli connection add type wifi ifname "$CLIENT" con-name "Profile Two" ssid "whyfy-test-b" \
    wifi-sec.key-mgmt wpa-psk wifi-sec.psk "whyfy-test-pass-b" \
    ipv4.method manual ipv4.addresses 10.43.1.2/24 ipv6.method disabled \
    connection.autoconnect no >/dev/null
nmcli connection add type wifi ifname "$CLIENT" con-name "Profile Three" ssid "whyfy-test-c" \
    wifi-sec.key-mgmt wpa-psk wifi-sec.psk "whyfy-test-pass-c" \
    ipv4.method manual ipv4.addresses 10.43.3.2/24 ipv6.method disabled \
    connection.autoconnect no >/dev/null
nmcli connection add type wifi ifname "$CLIENT" con-name "Profile Missing" ssid "whyfy-test-missing" \
    wifi-sec.key-mgmt wpa-psk wifi-sec.psk "whyfy-test-pass-m" \
    ipv4.method manual ipv4.addresses 10.43.2.2/24 ipv6.method disabled \
    connection.autoconnect no >/dev/null
for i in 1 2 3 4 5 6 7 8; do
    nmcli connection add type wifi ifname "$CLIENT" con-name "Profile Extra $i" \
        ssid "whyfy-extra-$i" \
        wifi-sec.key-mgmt wpa-psk wifi-sec.psk "whyfy-test-pass-x" \
        ipv4.method manual ipv4.addresses "10.44.$i.2/24" ipv6.method disabled \
        connection.autoconnect no >/dev/null
done
echo "saved NetworkManager profiles: 12 (Profiles One/Two/Three/Missing and Extra 1..8)"

sleep 2
"$PROBE_BIN" snapshot > "$WORK/snap.txt"
expect_line "$WORK/snap.txt" "location=4"
expect_line "$WORK/snap.txt" "power=1"
expect_line "$WORK/snap.txt" "iface.result=${#CLIENT}"
expect_line "$WORK/snap.txt" "iface=${CLIENT}"
expect_line "$WORK/snap.txt" "preferred.result=12"
expect_regex "$WORK/snap.txt" '^preferred\[[0-9]+\]=whyfy-test-a$'
expect_regex "$WORK/snap.txt" '^preferred\[[0-9]+\]=whyfy-test-b$'
expect_regex "$WORK/snap.txt" '^preferred\[[0-9]+\]=whyfy-test-c$'
expect_regex "$WORK/snap.txt" '^preferred\[[0-9]+\]=whyfy-test-missing$'
expect_regex "$WORK/snap.txt" '^preferred\[[0-9]+\]=whyfy-extra-8$'
grep '^preferred' "$WORK/snap.txt"
if grep -q 'Profile' "$WORK/snap.txt"; then
    echo "FAIL: saved networks returned connection profile names" >&2
    cat "$WORK/snap.txt" >&2
    exit 1
fi
expect_line "$WORK/snap.txt" "current.result=0"
expect_line "$WORK/snap.txt" "scan.result=1"
expect_line "$WORK/snap.txt" "scan.count=3"
expect_regex "$WORK/snap.txt" '^scan\[[0-9]+\]\.ssid=whyfy-test-a$'
expect_regex "$WORK/snap.txt" '^scan\[[0-9]+\]\.ssid=whyfy-test-b$'
expect_regex "$WORK/snap.txt" '^scan\[[0-9]+\]\.ssid=whyfy-test-c$'
expect_regex "$WORK/snap.txt" '^scan\[[0-9]+\]\.security=4$'
expect_regex "$WORK/snap.txt" '^scan\[[0-9]+\]\.phy=3$'
python3 - "$WORK/snap.txt" <<'PY'
import sys
text = open(sys.argv[1], encoding="utf-8").read().splitlines()
entries = {}
for line in text:
    if not line.startswith("scan[") or "." not in line:
        continue
    left, value = line.split("=", 1)
    idx, key = left[5:].split("].", 1)
    entries.setdefault(idx, {})[key] = value
assert len(entries) == 3, entries
by_ssid = {e.get("ssid"): e for e in entries.values()}
assert set(by_ssid) == {"whyfy-test-a", "whyfy-test-b", "whyfy-test-c"}, by_ssid
for ssid in ("whyfy-test-a", "whyfy-test-b", "whyfy-test-c"):
    e = by_ssid[ssid]
    assert e["rssi"].startswith("-") and e["rssi"] != "0", e
    assert len(e["bssid"]) == 17 and e["bssid"].count(":") == 5, e
a_rssi = int(by_ssid["whyfy-test-a"]["rssi"])
b_rssi = int(by_ssid["whyfy-test-b"]["rssi"])
c_rssi = int(by_ssid["whyfy-test-c"]["rssi"])
assert a_rssi - b_rssi >= 10, (a_rssi, b_rssi)
assert b_rssi < c_rssi < a_rssi, (a_rssi, b_rssi, c_rssi)
print("scan dBm: A=%d B=%d C=%d" % (a_rssi, b_rssi, c_rssi))
PY

echo "-- failed join to saved network not in scan (-12)"
"$PROBE_BIN" join whyfy-test-missing > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-12"

echo "-- failed join to unsaved network (-23)"
"$PROBE_BIN" join whyfy-not-saved > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-23"

echo "-- invalid UTF-8 SSID (-1)"
"$PROBE_BIN" join-invalid > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.invalid.result=-1"

echo "-- Wi-Fi off maps to power=0 / scan=-2 / join=-2"
nmcli radio wifi off >/dev/null
sleep 1
"$PROBE_BIN" snapshot > "$WORK/off.txt"
expect_line "$WORK/off.txt" "power=0"
expect_line "$WORK/off.txt" "current.result=0"
expect_line "$WORK/off.txt" "scan.result=-2"
"$PROBE_BIN" join whyfy-test-b > "$WORK/j.txt"
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=-2"
nmcli radio wifi on >/dev/null
for _ in $(seq 1 30); do
    state="$(nmcli -t -f DEVICE,STATE device status 2>/dev/null | awk -F: -v d="$CLIENT" '$1==d {print $2}')"
    [ "$state" = "disconnected" ] && break
    sleep 1
done

echo "-- join saved network B by SSID"
"$PROBE_BIN" join whyfy-test-b > "$WORK/j.txt"
if ! grep -qxF 'join.ssid.result=1' "$WORK/j.txt"; then
    cat "$WORK/j.txt" >&2
    dump_net_state
    exit 1
fi
cat "$WORK/j.txt"
expect_line "$WORK/j.txt" "join.ssid.result=1"
expect_line "$WORK/j.txt" "join.ssid.detail=0"
"$PROBE_BIN" current > "$WORK/current.txt"
cat "$WORK/current.txt"
expect_line "$WORK/current.txt" "current.result=1"
expect_line "$WORK/current.txt" "current.ssid=whyfy-test-b"
expect_regex "$WORK/current.txt" '^current\.rssi=-[0-9]+$'
expect_regex "$WORK/current.txt" '^current\.bssid=([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}$'
expect_line "$WORK/current.txt" "current.phy=3"
expect_line "$WORK/current.txt" "current.security=4"

echo "-- idle connected cost on simulated radios (12 saved profiles, steady 60 s window)"
rm -f "$WORK/idle.ready"
"$PROBE_BIN" idle 70 "$WORK/idle.ready" > "$WORK/idle.txt" &
IDLE_PID=$!
for _ in $(seq 1 100); do
    [ -f "$WORK/idle.ready" ] && break
    sleep 0.05
done
test -f "$WORK/idle.ready"
sleep 5
dbus-monitor --system "type='method_call',destination='org.freedesktop.NetworkManager'" \
    > "$WORK/nm_calls.txt" 2> "$WORK/nm_calls.err" &
MON_PID=$!
sleep 60
kill "$MON_PID" 2>/dev/null || true
wait "$MON_PID" 2>/dev/null || true
wait "$IDLE_PID"
cat "$WORK/idle.txt"
expect_line "$WORK/idle.txt" "idle.last_rc=1"
expect_line "$WORK/idle.txt" "idle.last_power=1"
python3 - "$WORK/nm_calls.txt" <<'PY'
import collections
import re
import sys
lines = [l for l in open(sys.argv[1], encoding="utf-8", errors="replace")
         if l.startswith("method call ")]
first = None
members = collections.Counter()
sites = collections.Counter()
times = []
for line in lines:
    m = re.search(r"time=([0-9.]+)", line)
    t = float(m.group(1)) if m else 0.0
    if first is None:
        first = t
    times.append(t - first)
    mem = re.search(r"member=([^; ]+)", line)
    members[mem.group(1) if mem else "?"] += 1
    ifc = re.search(r"interface=([^; ]+)", line)
    path = re.search(r"path=([^; ]+)", line)
    sites[(ifc.group(1) if ifc else "?", path.group(1) if path else "?")] += 1
for k, v in members.most_common():
    print("radios.idle.member=%s:%d" % (k, v))
print("radios.idle.call_times_s=" + ",".join("%.1f" % t for t in times))
for combo, count in sites.most_common():
    print("radios.idle.call_site=%d %s %s" % (count, combo[0], combo[1]))
PY
radios_calls=$(grep -c '^method call ' "$WORK/nm_calls.txt" || true)
radios_limit=60
awk -v c="$radios_calls" -v lim="$radios_limit" 'BEGIN { printf "radios.idle.calls=%d\nradios.idle.calls_per_s=%.2f\nradios.idle.limit=%d\n", c, c / 60.0, lim }'
radios_cpu_ms=$(sed -n 's/^idle\.cpu_ms=//p' "$WORK/idle.txt")
radios_idle_sec=$(sed -n 's/^idle\.seconds=//p' "$WORK/idle.txt")
echo "radios.idle.cpu_ms=$radios_cpu_ms"
awk -v c="$radios_cpu_ms" -v s="$radios_idle_sec" 'BEGIN { if (s > 0) printf "radios.idle.cpu_ms_per_10s=%.1f\n", c * 10.0 / s }'
if [ "$radios_calls" -lt 10 ]; then
    echo "FAIL: radios.idle.calls=$radios_calls is below 10; dbus-monitor missed expected state refresh calls" >&2
    exit 1
fi
if [ "$radios_calls" -gt "$radios_limit" ]; then
    echo "FAIL: radios.idle.calls=$radios_calls exceeds limit $radios_limit over 60 s" >&2
    exit 1
fi

echo "-- change detection on simulated radios: current network"
rm -f "$WORK/trigger-current" "$WORK/nm_monitor.log"
"$PROBE_BIN" detect-current "$WORK/trigger-current" whyfy-test-a 20000 > "$WORK/detect_current.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.ready=1$' "$WORK/detect_current.txt" 2>/dev/null && break
    sleep 0.05
done
grep -q '^detect.ready=1$' "$WORK/detect_current.txt"
python3 - "$WORK/nm_monitor.log" <<'PY' &
import signal
import subprocess
import sys
import time
out = open(sys.argv[1], "a", buffering=1)
p = subprocess.Popen(["nmcli", "monitor"], stdout=subprocess.PIPE,
                     stderr=subprocess.STDOUT, text=True, bufsize=1)
def stop(signum, frame):
    p.terminate()
    sys.exit(0)
signal.signal(signal.SIGTERM, stop)
for line in p.stdout:
    out.write("%d %s" % (int(time.time() * 1000), line))
    out.flush()
PY
MONITOR_PID=$!
sleep 0.2
# The probe watches from before the connection is requested; the trigger
# starts its clock before nmcli asks NetworkManager to connect.
touch "$WORK/trigger-current"
wf_trigger_ms=$(date +%s%3N)
nmcli connection up "Profile One" > "$WORK/nmcli_up.txt" 2>&1 &
NMCLI_PID=$!
wait "$DPID"
if ! wait "$NMCLI_PID"; then
    echo "FAIL: nmcli connection up Profile One failed" >&2
    cat "$WORK/nmcli_up.txt" >&2
    exit 1
fi
nm_seen_ms=0
for _ in $(seq 1 100); do
    nm_seen_ms=$(awk -v dev="$CLIENT" '$2 == dev ":" && $3 == "connected" {print $1; exit}' "$WORK/nm_monitor.log")
    [ -n "$nm_seen_ms" ] && break
    sleep 0.05
done
kill "$MONITOR_PID" 2>/dev/null || true
wait "$MONITOR_PID" 2>/dev/null || true
if [ -z "$nm_seen_ms" ]; then
    echo "FAIL: NetworkManager monitor did not report Profile One connected" >&2
    cat "$WORK/nm_monitor.log" >&2
    cat "$WORK/nmcli_up.txt" >&2
    exit 1
fi
cat "$WORK/detect_current.txt"
echo "radios.nm_monitor_timeline_ms:"
cat "$WORK/nm_monitor.log"
expect_line "$WORK/detect_current.txt" "detect.current_ok=1"
expect_line "$WORK/detect_current.txt" "detect.current_ssid=whyfy-test-a"
radios_detect_ms=$(sed -n 's/^detect\.current_ms=//p' "$WORK/detect_current.txt")
wf_seen_ms=$(sed -n 's/^detect\.match_ms=//p' "$WORK/detect_current.txt")
if [ -z "$wf_seen_ms" ] || [ "$wf_seen_ms" -eq 0 ]; then
    wf_seen_ms=$((wf_trigger_ms + radios_detect_ms))
fi
delay_ms=$((wf_seen_ms - nm_seen_ms))
echo "radios.detect.nm_connected_ms=$nm_seen_ms"
echo "radios.detect.wf_trigger_ms=$wf_trigger_ms"
echo "radios.detect.wf_seen_ms=$wf_seen_ms"
echo "radios.detect.current_since_trigger_ms=$radios_detect_ms"
echo "radios.detect.whyfy_after_nm_ms=$delay_ms"
if [ "$delay_ms" -gt 1500 ]; then
    echo "FAIL: whyfy reported connected ${delay_ms} ms after NetworkManager did (limit 1500 ms)" >&2
    exit 1
fi
"$PROBE_BIN" join whyfy-test-b > "$WORK/jback_b.txt"
expect_line "$WORK/jback_b.txt" "join.ssid.result=1"

echo "-- change detection on simulated radios: saved connection removed"
rm -f "$WORK/trigger-saved"
"$PROBE_BIN" detect-saved "$WORK/trigger-saved" whyfy-extra-8 0 5000 > "$WORK/detect_remove.txt" &
DPID=$!
for _ in $(seq 1 100); do
    grep -q '^detect.saved_ready=1$' "$WORK/detect_remove.txt" 2>/dev/null && break
    sleep 0.05
done
touch "$WORK/trigger-saved"
nmcli connection delete "Profile Extra 8" >/dev/null
wait "$DPID"
cat "$WORK/detect_remove.txt"
expect_line "$WORK/detect_remove.txt" "detect.saved_ok=1"
radios_saved_ms=$(sed -n 's/^detect\.saved_ms=//p' "$WORK/detect_remove.txt")
echo "radios.detect.saved_ms=$radios_saved_ms"
test "$radios_saved_ms" -lt 5000

echo "-- current network across one scan while connected to B"
"$PROBE_BIN" scan-watch > "$WORK/watch.txt"
cat "$WORK/watch.txt"
if grep -q 'current.rc=0\|current.rc=-1\|current.rc=-2' "$WORK/watch.txt"; then
    dump_net_state
    echo "FAIL: current network disappeared during scan" >&2
    exit 1
fi

echo "-- wrong-password join fails and restores previous network B"
nmcli connection modify "Profile One" wifi-sec.psk "whyfy-test-wrong-pass"
sleep 0.5
start_signal_log wrong_password
t0=$(date +%s%3N)
"$PROBE_BIN" join whyfy-test-a > "$WORK/jroll.txt"
join_ms=$(( $(date +%s%3N) - t0 ))
cat "$WORK/jroll.txt"
echo "wrong_password.join_ms=$join_ms"
if grep -qxF 'join.ssid.result=1' "$WORK/jroll.txt"; then
    echo "FAIL: wrong-password join unexpectedly succeeded" >&2
    dump_net_state
    exit 1
fi
expect_regex "$WORK/jroll.txt" '^join\.ssid\.result=-(12|14|23|24)$'
wait_current_state "current.ssid=whyfy-test-b" "$WORK/current_rollback.txt"
cat "$WORK/current_rollback.txt"
expect_line "$WORK/current_rollback.txt" "current.result=1"
expect_line "$WORK/current_rollback.txt" "current.ssid=whyfy-test-b"
stop_signal_log wrong_password

echo "-- disconnect during activation stands instead of rollback"
start_signal_log device_disconnect
"$PROBE_BIN" join whyfy-test-a > "$WORK/jdisc.txt" &
JPID=$!
seen=0
for _ in $(seq 1 200); do
    state_out=$(nmcli -t -f GENERAL.CONNECTION,GENERAL.STATE device show "$CLIENT" 2>/dev/null || true)
    if printf '%s\n' "$state_out" | grep -qxF 'GENERAL.CONNECTION:Profile One'; then
        seen=1
        break
    fi
    if ! kill -0 "$JPID" 2>/dev/null; then
        break
    fi
    sleep 0.05
done
if [ "$seen" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-a did not reach activating state" >&2
    dump_net_state
    exit 1
fi
echo "disconnect.activation.from=whyfy-test-b"
echo "disconnect.activation.join=whyfy-test-a"
nmcli device disconnect "$CLIENT" >/dev/null 2>&1 || true
echo "disconnect.activation.nm_state=$(nmcli -t -f GENERAL.CONNECTION,GENERAL.STATE device show "$CLIENT" 2>/dev/null | tr '\n' ' ')"
wait "$JPID"
cat "$WORK/jdisc.txt"
expect_line "$WORK/jdisc.txt" "join.ssid.result=-24"
"$PROBE_BIN" current > "$WORK/current_disc.txt"
cat "$WORK/current_disc.txt"
expect_line "$WORK/current_disc.txt" "current.result=0"
sleep 1.5
"$PROBE_BIN" current > "$WORK/current_disc2.txt"
cat "$WORK/current_disc2.txt"
expect_line "$WORK/current_disc2.txt" "current.result=0"
echo "disconnect.activation.stayed=disconnected"
stop_signal_log device_disconnect
"$PROBE_BIN" join whyfy-test-b > "$WORK/jback_after_disc.txt"
expect_line "$WORK/jback_after_disc.txt" "join.ssid.result=1"

echo "-- nmcli connection down during activation stands instead of rollback"
start_signal_log connection_down
"$PROBE_BIN" join whyfy-test-a > "$WORK/jdown.txt" &
JPID=$!
seen=0
for _ in $(seq 1 200); do
    state_out=$(nmcli -t -f GENERAL.CONNECTION,GENERAL.STATE device show "$CLIENT" 2>/dev/null || true)
    if printf '%s\n' "$state_out" | grep -qxF 'GENERAL.CONNECTION:Profile One'; then
        seen=1
        break
    fi
    if ! kill -0 "$JPID" 2>/dev/null; then
        break
    fi
    sleep 0.05
done
if [ "$seen" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-a did not reach activating state" >&2
    dump_net_state
    exit 1
fi
echo "connection_down.activation.from=whyfy-test-b"
echo "connection_down.activation.join=whyfy-test-a"
nmcli connection down "Profile One" >/dev/null 2>&1 || true
echo "connection_down.activation.nm_state=$(nmcli -t -f GENERAL.CONNECTION,GENERAL.STATE device show "$CLIENT" 2>/dev/null | tr '\n' ' ')"
wait "$JPID"
cat "$WORK/jdown.txt"
expect_line "$WORK/jdown.txt" "join.ssid.result=-24"
"$PROBE_BIN" current > "$WORK/current_down.txt"
cat "$WORK/current_down.txt"
expect_line "$WORK/current_down.txt" "current.result=0"
sleep 1.5
"$PROBE_BIN" current > "$WORK/current_down2.txt"
cat "$WORK/current_down2.txt"
expect_line "$WORK/current_down2.txt" "current.result=0"
stop_signal_log connection_down
echo "connection_down.activation.stayed=disconnected"
"$PROBE_BIN" join whyfy-test-b > "$WORK/jback_after_down.txt"
expect_line "$WORK/jback_after_down.txt" "join.ssid.result=1"

echo "-- join preempted by user picking whyfy-test-c stops at once and does not roll back"
# Keep Profile One's wrong password so the join to whyfy-test-a stays pending
# while the user selects Profile Three (whyfy-test-c).
start_signal_log user_switch
"$PROBE_BIN" join whyfy-test-a > "$WORK/jtakeover.txt" &
JOIN_PID=$!
seen=0
for _ in $(seq 1 100); do
    if nmcli -t -f NAME,DEVICE connection show --active 2>/dev/null | grep -q '^Profile One:'; then
        seen=1
        break
    fi
    if ! kill -0 "$JOIN_PID" 2>/dev/null; then
        break
    fi
    sleep 0.05
done
if [ "$seen" -ne 1 ]; then
    echo "FAIL: join to whyfy-test-a did not reach activating state" >&2
    dump_net_state
    exit 1
fi
echo "takeover.from=whyfy-test-b"
echo "takeover.join=whyfy-test-a"
echo "takeover.user=whyfy-test-c"
taken_ms0=$(date +%s%3N)
nmcli connection up "Profile Three" >/dev/null
wait "$JOIN_PID"
taken_ms=$(( $(date +%s%3N) - taken_ms0 ))
cat "$WORK/jtakeover.txt"
echo "takeover.join_ms=$taken_ms"
expect_line "$WORK/jtakeover.txt" "join.ssid.result=-24"
test "$taken_ms" -lt 6000
current_c=0
for _ in $(seq 1 50); do
    "$PROBE_BIN" current > "$WORK/current_takeover.txt"
    if grep -qxF 'current.ssid=whyfy-test-c' "$WORK/current_takeover.txt"; then
        current_c=1
        break
    fi
    sleep 0.2
done
cat "$WORK/current_takeover.txt"
if [ "$current_c" -ne 1 ]; then
    echo "FAIL: user's whyfy-test-c connection was overridden" >&2
    dump_net_state
    exit 1
fi
echo "takeover.kept=whyfy-test-c"
stop_signal_log user_switch
nmcli connection modify "Profile One" wifi-sec.psk "whyfy-test-pass-a"
sleep 0.5
"$PROBE_BIN" join whyfy-test-b > "$WORK/jback.txt"
cat "$WORK/jback.txt"
expect_line "$WORK/jback.txt" "join.ssid.result=1"

echo "-- target vanishes while joining restores the old network"
start_signal_log target_vanished
if [ -f "$WORK/hostapd-a.pid" ]; then
    kill "$(cat "$WORK/hostapd-a.pid")" 2>/dev/null || true
fi
sleep 1
t0=$(date +%s%3N)
"$PROBE_BIN" join whyfy-test-a > "$WORK/jvanish.txt"
vanish_ms=$(( $(date +%s%3N) - t0 ))
cat "$WORK/jvanish.txt"
echo "target_vanished.join_ms=$vanish_ms"
expect_regex "$WORK/jvanish.txt" '^join\.ssid\.result=-(12|14|23|24)$'
wait_current_state "current.ssid=whyfy-test-b" "$WORK/current_vanish.txt"
cat "$WORK/current_vanish.txt"
expect_line "$WORK/current_vanish.txt" "current.result=1"
expect_line "$WORK/current_vanish.txt" "current.ssid=whyfy-test-b"
stop_signal_log target_vanished
rm -f "$WORK/hostapd-a.pid"
: > "$WORK/hostapd-a.log"
hostapd -B -P "$WORK/hostapd-a.pid" "$WORK/hostapd-a.conf" > "$WORK/hostapd-a.log" 2>&1
sleep 3
nmcli device wifi rescan >/dev/null 2>&1 || true
scan_a=0
for _ in $(seq 1 10); do
    "$PROBE_BIN" scan > "$WORK/scan_after_a.txt" || true
    if grep -q 'ssid=whyfy-test-a' "$WORK/scan_after_a.txt"; then
        scan_a=1
        break
    fi
    sleep 1
done
if [ "$scan_a" -ne 1 ]; then
    echo "FAIL: hostapd A did not return after target-vanished test" >&2
    cat "$WORK/scan_after_a.txt" >&2
    cat "$WORK/hostapd-a.log" >&2 || true
    exit 1
fi
"$PROBE_BIN" join whyfy-test-b > "$WORK/jback_after_vanish.txt"
expect_line "$WORK/jback_after_vanish.txt" "join.ssid.result=1"

echo "-- DHCP failure while joining restores the old network"
nmcli connection modify "Profile One" ipv4.method auto ipv4.addresses "" ipv4.dhcp-timeout 2
sleep 0.5
start_signal_log dhcp_failure
t0=$(date +%s%3N)
"$PROBE_BIN" join whyfy-test-a > "$WORK/jdhcp.txt"
dhcp_ms=$(( $(date +%s%3N) - t0 ))
cat "$WORK/jdhcp.txt"
echo "dhcp_failure.join_ms=$dhcp_ms"
expect_regex "$WORK/jdhcp.txt" '^join\.ssid\.result=-(14|24)$'
wait_current_state "current.ssid=whyfy-test-b" "$WORK/current_dhcp.txt"
cat "$WORK/current_dhcp.txt"
expect_line "$WORK/current_dhcp.txt" "current.result=1"
expect_line "$WORK/current_dhcp.txt" "current.ssid=whyfy-test-b"
stop_signal_log dhcp_failure
nmcli connection modify "Profile One" ipv4.method manual ipv4.addresses 10.43.0.2/24 ipv4.dhcp-timeout 0
sleep 0.5
"$PROBE_BIN" join whyfy-test-b > "$WORK/jback_after_dhcp.txt"
expect_line "$WORK/jback_after_dhcp.txt" "join.ssid.result=1"

echo "-- activation refused by NetworkManager leaves the old network alone"
start_signal_log activation_refused
cp "$PROBE_BIN" /tmp/wf_probe_nobody
chmod 755 /tmp/wf_probe_nobody
if command -v runuser >/dev/null 2>&1; then
    timeout 20 runuser -u nobody -- /tmp/wf_probe_nobody join whyfy-test-a > "$WORK/jrefused.txt" 2> "$WORK/jrefused.err" || true
else
    timeout 20 su -s /bin/sh nobody -c "/tmp/wf_probe_nobody join whyfy-test-a" > "$WORK/jrefused.txt" 2> "$WORK/jrefused.err" || true
fi
cat "$WORK/jrefused.txt"
cat "$WORK/jrefused.err" >&2 || true
expect_line "$WORK/jrefused.txt" "join.ssid.result=-23"
"$PROBE_BIN" current > "$WORK/current_refused.txt"
cat "$WORK/current_refused.txt"
expect_line "$WORK/current_refused.txt" "current.result=1"
expect_line "$WORK/current_refused.txt" "current.ssid=whyfy-test-b"
stop_signal_log activation_refused

echo "-- full Whyfy app auto-switches B -> A"
bash "$HERE/app_checks.sh" "$WHYFY_BIN" "$PROBE_BIN" "$WORK" whyfy-test-b whyfy-test-a

echo "REAL simulated-radio proof passed"
