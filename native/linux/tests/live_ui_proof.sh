#!/usr/bin/env bash
# Live installed-app proof on simulated radios (mac80211_hwsim) with real
# NetworkManager, GTK under Xvfb and a StatusNotifierWatcher tray host.
# Run as root inside a private session bus and X display:
#   dbus-run-session -- xvfb-run -a -s "-screen 0 1280x1024x24" \
#       bash native/linux/tests/live_ui_proof.sh /usr/bin/whyfy build/live-ui
set -euo pipefail

WHYFY_BIN="${1:-/usr/bin/whyfy}"
OUT="${2:-$PWD/build/live-ui}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SHOTS="$OUT/screenshots"
IDLE_SECONDS="${WHYFY_IDLE_SECONDS:-120}"
VERSION="$(tr -d '\r\n' < "$ROOT/VERSION")"

say() { printf '%s\n' "$*"; }
fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }
[ "$(id -u)" -eq 0 ] || fail "run the simulated-radio proof as root (needs hwsim, hostapd and NetworkManager)."
[ -n "${DISPLAY:-}" ] || fail "DISPLAY is not set; run under xvfb-run."
[ -n "${DBUS_SESSION_BUS_ADDRESS:-}" ] || fail "no session bus; run under dbus-run-session."
[ -x "$WHYFY_BIN" ] || fail "installed binary not found: $WHYFY_BIN"
for tool in nmcli iw ip hostapd modprobe xdotool import convert python3 dbus-monitor getconf; do
    command -v "$tool" >/dev/null 2>&1 || fail "missing tool: $tool"
done

mkdir -p "$SHOTS"
rm -f "$SHOTS"/*.png "$OUT/idle-metrics.txt" "$OUT"/idle-*.txt
WORK="$(mktemp -d /tmp/whyfy-live-ui-XXXXXX)"
APP_HOME="$WORK/home"
RUN_DIR="$WORK/run"
CACHE_DIR="$WORK/cache"
mkdir -p "$APP_HOME/.config/whyfy" "$APP_HOME/.local/state" "$RUN_DIR" "$CACHE_DIR"
chmod 700 "$RUN_DIR"
TRAY_STATE="$WORK/tray.service"
TRAY_LOG="$WORK/tray.log"
LOG_FILE="$APP_HOME/.local/state/whyfy/logs/whyfy.log"
STATUS_FILE="$APP_HOME/.local/state/whyfy/status.txt"

APP_PID=""
TRAY_PID=""
HOSTAPD_A_PID=""
HOSTAPD_B_PID=""
NM_PID=""
WIFI_OFF=0
CLIENT=""

cleanup() {
    if [ "$WIFI_OFF" -eq 1 ]; then
        nmcli radio wifi on >/dev/null 2>&1 || true
    fi
    if [ -n "$APP_PID" ] && kill -0 "$APP_PID" 2>/dev/null; then
        kill "$APP_PID" 2>/dev/null || true
        wait "$APP_PID" 2>/dev/null || true
    fi
    if [ -n "$TRAY_PID" ] && kill -0 "$TRAY_PID" 2>/dev/null; then
        kill "$TRAY_PID" 2>/dev/null || true
        wait "$TRAY_PID" 2>/dev/null || true
    fi
    for rf in "$WORK/hostapd-a.pid" "$WORK/hostapd-b.pid"; do
        if [ -f "$rf" ]; then
            kill "$(cat "$rf")" 2>/dev/null || true
        fi
    done
    if [ -n "$NM_PID" ] && kill -0 "$NM_PID" 2>/dev/null; then
        kill "$NM_PID" 2>/dev/null || true
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

# ---------------------------------------------------------------------------
# Simulated radios: mac80211_hwsim + hostapd APs + NetworkManager
# ---------------------------------------------------------------------------
say "== setting up simulated radios and real NetworkManager =="
mapfile -t WLANS < <(
    for d in /sys/class/net/*; do
        if [ -e "$d/phy80211" ]; then basename "$d"; fi
    done | sort -V
)
if [ "${#WLANS[@]}" -lt 3 ]; then
    modprobe mac80211_hwsim radios=3
    sleep 2
    mapfile -t WLANS < <(
        for d in /sys/class/net/*; do
            if [ -e "$d/phy80211" ]; then basename "$d"; fi
        done | sort -V
    )
fi
[ "${#WLANS[@]}" -ge 3 ] || { iw dev >&2 || true; fail "expected 3 hwsim wlan interfaces"; }
AP_A="${WLANS[0]}"
AP_B="${WLANS[1]}"
CLIENT="${WLANS[2]}"
say "interfaces: AP_A=$AP_A AP_B=$AP_B CLIENT=$CLIENT"

systemctl stop NetworkManager.service wpa_supplicant.service 2>/dev/null || true
pkill -x NetworkManager 2>/dev/null || true
pkill -x wpa_supplicant 2>/dev/null || true
pkill -x hostapd 2>/dev/null || true
sleep 1
rfkill unblock wifi 2>/dev/null || true

cat > "$WORK/hostapd-a.conf" <<CONF
interface=${AP_A}
driver=nl80211
ctrl_interface=/run/whyfy-live-hostapd-a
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
CONF
cat > "$WORK/hostapd-b.conf" <<CONF
interface=${AP_B}
driver=nl80211
ctrl_interface=/run/whyfy-live-hostapd-b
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
CONF
mkdir -p /run/whyfy-live-hostapd-a /run/whyfy-live-hostapd-b
hostapd -B -P "$WORK/hostapd-a.pid" "$WORK/hostapd-a.conf" > "$WORK/hostapd-a.log" 2>&1
hostapd -B -P "$WORK/hostapd-b.pid" "$WORK/hostapd-b.conf" > "$WORK/hostapd-b.log" 2>&1
sleep 2
for x in a b; do
    [ -f "$WORK/hostapd-$x.pid" ] && kill -0 "$(cat "$WORK/hostapd-$x.pid")" 2>/dev/null || {
        cat "$WORK/hostapd-$x.log" >&2 || true
        fail "hostapd $x did not start"
    }
done
say "hostapd A/B started on $AP_A/$AP_B"

[ -d /sys/kernel/debug/ieee80211 ] || mount -t debugfs none /sys/kernel/debug 2>/dev/null || true
PHY_A="$(basename "$(readlink -f "/sys/class/net/${AP_A}/phy80211")")"
PHY_B="$(basename "$(readlink -f "/sys/class/net/${AP_B}/phy80211")")"
RX_A="/sys/kernel/debug/ieee80211/${PHY_A}/hwsim/rx_rssi"
RX_B="/sys/kernel/debug/ieee80211/${PHY_B}/hwsim/rx_rssi"
[ -w "$RX_A" ] && [ -w "$RX_B" ] || fail "hwsim rx_rssi debugfs not writable ($RX_A, $RX_B)"
python3 - "$RX_A" -70 "$RX_B" -95 <<'PY'
import sys
for path, value in zip(sys.argv[1::2], sys.argv[2::2]):
    with open(path, "w", encoding="ascii") as f:
        f.write(str(int(value) % (1 << 64)))
PY
say "hwsim rx_rssi: A=-70 B=-95"

cat > /etc/NetworkManager/conf.d/90-whyfy-live-ui.conf <<CONF
[main]
plugins=keyfile
[device]
wifi.scan-rand-mac-address=no
wifi.backend=wpa_supplicant
[keyfile]
unmanaged-devices=interface-name:${AP_A};interface-name:${AP_B}
CONF
mkdir -p /run/NetworkManager /var/lib/NetworkManager
systemctl unmask NetworkManager.service 2>/dev/null || true
systemctl restart NetworkManager.service 2>/dev/null || true
sleep 2
if ! pgrep -x NetworkManager >/dev/null 2>&1; then
    NetworkManager --no-daemon --log-level=INFO > "$WORK/nm.log" 2>&1 &
    NM_PID=$!
fi
ready=0
for _ in $(seq 1 60); do
    if nmcli general status >/dev/null 2>&1; then ready=1; break; fi
    sleep 1
done
[ "$ready" -eq 1 ] || { cat "$WORK/nm.log" >&2 2>/dev/null || true; fail "NetworkManager did not start"; }
nmcli radio wifi on >/dev/null 2>&1 || true

client_ready=0
for _ in $(seq 1 30); do
    state="$(nmcli -t -f DEVICE,STATE device status 2>/dev/null | awk -F: -v d="$CLIENT" '$1==d {print $2}')"
    if [ "$state" = "disconnected" ]; then client_ready=1; break; fi
    sleep 1
done
[ "$client_ready" -eq 1 ] || { nmcli device status >&2 || true; fail "$CLIENT was not managed as disconnected"; }

for name in "Profile One" "Profile Two"; do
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
nmcli connection up "Profile Two" >/dev/null
connected=0
for _ in $(seq 1 40); do
    state="$(nmcli -t -f DEVICE,STATE device status 2>/dev/null | awk -F: -v d="$CLIENT" '$1==d {print $2}')"
    if [ "$state" = "connected" ] && iw dev "$CLIENT" link 2>/dev/null | grep -q 'SSID: whyfy-test-b'; then
        connected=1; break
    fi
    sleep 1
done
[ "$connected" -eq 1 ] || { iw dev "$CLIENT" link >&2 || true; fail "client did not connect to whyfy-test-b"; }
say "client connected to whyfy-test-b"

# ---------------------------------------------------------------------------
# Tray host (StatusNotifierWatcher) and app helpers
# ---------------------------------------------------------------------------
python3 "$HERE/tray_host.py" serve --state-file "$TRAY_STATE" > "$TRAY_LOG" 2>&1 &
TRAY_PID=$!
for _ in $(seq 1 100); do
    grep -q 'tray_host: serving' "$TRAY_LOG" 2>/dev/null && break
    kill -0 "$TRAY_PID" 2>/dev/null || { cat "$TRAY_LOG" >&2; fail "tray host exited"; }
    sleep 0.05
done
grep -q 'tray_host: serving' "$TRAY_LOG" || { cat "$TRAY_LOG" >&2; fail "tray host did not start"; }

start_app() {
    local label=$1
    HOME="$APP_HOME" \
        XDG_CONFIG_HOME="$APP_HOME/.config" \
        XDG_STATE_HOME="$APP_HOME/.local/state" \
        XDG_RUNTIME_DIR="$RUN_DIR" \
        XDG_CACHE_HOME="$CACHE_DIR" \
        "$WHYFY_BIN" > "$WORK/app-$label.out" 2>&1 &
    APP_PID=$!
    local seen=0
    for _ in $(seq 1 150); do
        if ! kill -0 "$APP_PID" 2>/dev/null; then
            cat "$WORK/app-$label.out" >&2 || true
            fail "Whyfy ($label) exited during startup"
        fi
        if grep -q "StatusNotifierItem-${APP_PID}-1" "$TRAY_STATE" 2>/dev/null; then
            seen=1; break
        fi
        sleep 0.1
    done
    [ "$seen" -eq 1 ] || fail "Whyfy ($label) did not register its tray item"
    say "-- app started ($label, pid $APP_PID, tray service $(grep -m1 '^org.kde.StatusNotifierItem-' "$TRAY_STATE"))"
}

wait_log() {
    local pattern=$1 timeout=${2:-20} start=$SECONDS
    while ! grep -qF -- "$pattern" "$LOG_FILE" 2>/dev/null; do
        if [ $((SECONDS - start)) -ge "$timeout" ]; then
            tail -80 "$LOG_FILE" >&2 2>/dev/null || true
            fail "log did not contain: $pattern (within ${timeout}s)"
        fi
        if [ -n "$APP_PID" ] && ! kill -0 "$APP_PID" 2>/dev/null; then
            fail "Whyfy exited while waiting for log: $pattern"
        fi
        sleep 0.1
    done
}

log_count() {
    local pattern=$1
    if [ -f "$LOG_FILE" ]; then grep -cF -- "$pattern" "$LOG_FILE" || true; else echo 0; fi
}

wait_status() {
    local pattern=$1 timeout=${2:-20} start=$SECONDS
    while ! grep -qF -- "$pattern" "$STATUS_FILE" 2>/dev/null; do
        if [ $((SECONDS - start)) -ge "$timeout" ]; then
            [ -f "$STATUS_FILE" ] && cat "$STATUS_FILE" >&2 || true
            fail "status did not contain: $pattern (within ${timeout}s)"
        fi
        if [ -n "$APP_PID" ] && ! kill -0 "$APP_PID" 2>/dev/null; then
            fail "Whyfy exited while waiting for status: $pattern"
        fi
        sleep 0.1
    done
}

tray_title() {
    python3 "$HERE/tray_host.py" title --state-file "$TRAY_STATE" --timeout 5
}

wait_title_equals() {
    local want=$1 timeout=${2:-15} start=$SECONDS
    while :; do
        local now
        now="$(tray_title 2>/dev/null || true)"
        if [ "$now" = "$want" ]; then return 0; fi
        if [ $((SECONDS - start)) -ge "$timeout" ]; then
            fail "tray title did not become '$want' (got '$now')"
        fi
        sleep 0.1
    done
}

assert_menu() {
    local auto_state=$1 scan_enabled=$2 auto_enabled=$3
    local json
    json="$(python3 "$HERE/tray_host.py" layout --state-file "$TRAY_STATE" --timeout 5)"
    python3 - "$json" "$auto_state" "$scan_enabled" "$auto_enabled" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
want_auto, want_scan, want_auto_enabled = int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
items = {item["label"]: item for item in data["items"] if item["label"]}
for label in ("Open Whyfy", "Scan now", "Auto switch", "Quit"):
    assert label in items, (label, items)
def enabled(label):
    return 1 if items[label]["enabled"] else 0
assert enabled("Scan now") == want_scan, items["Scan now"]
assert enabled("Auto switch") == want_auto_enabled, items["Auto switch"]
assert items["Auto switch"]["toggle_state"] == want_auto, items["Auto switch"]
assert items["Quit"]["enabled"], items["Quit"]
print("menu ok: auto_state=%s scan_enabled=%s auto_enabled=%s revision=%s" % (
    items["Auto switch"]["toggle_state"], enabled("Scan now"), enabled("Auto switch"), data["revision"]))
PY
}

menu_click() {
    local id=$1
    python3 "$HERE/tray_host.py" click --state-file "$TRAY_STATE" --id "$id" --event clicked --timeout 5 >/dev/null
}

window_id() {
    xdotool search --onlyvisible --name '^Whyfy$' 2>/dev/null | head -n 1 || true
}

wait_window_visible() {
    local timeout=${1:-10} start=$SECONDS
    while [ -z "$(window_id)" ]; do
        [ $((SECONDS - start)) -ge "$timeout" ] && fail "popover window did not appear"
        sleep 0.1
    done
}

wait_window_hidden() {
    local timeout=${1:-10} start=$SECONDS
    while [ -n "$(window_id)" ]; do
        [ $((SECONDS - start)) -ge "$timeout" ] && fail "popover window did not hide"
        sleep 0.1
    done
}

click_popover() {
    local control=$1
    local wid x y
    wid="$(window_id)"
    [ -n "$wid" ] || fail "popover not visible for click $control"
    xdotool windowfocus "$wid" 2>/dev/null || true
    eval "$(xdotool getwindowgeometry --shell "$wid")"
    # The popover is 356 wide plus 2*margin; Xvfb has no compositor so
    # margin is 0, while a composited desktop uses 24.
    local margin=$(( (WIDTH - 356) / 2 ))
    local footer_y=$(( HEIGHT - margin - 31 ))
    case "$control" in
        scan) x=$((margin + 95)); y=$((margin + 162)) ;;
        reconnect) x=$((margin + 261)); y=$((margin + 162)) ;;
        auto) x=$((margin + 178)); y=$((margin + 229)) ;;
        login) x=$((margin + 85)); y=$footer_y ;;
        quit) x=$((WIDTH - margin - 44)); y=$footer_y ;;
        *) fail "unknown popover control: $control" ;;
    esac
    xdotool mousemove --window "$wid" "$x" "$y" click 1
    sleep 0.35
}

screenshot() {
    local name=$1
    local wid path="$SHOTS/$name.png"
    wid="$(window_id)"
    [ -n "$wid" ] || fail "no visible Whyfy window for screenshot $name"
    import -window "$wid" "$path"
    [ -s "$path" ] || fail "screenshot $name is empty"
    say "screenshot: $path ($(stat -c%s "$path") bytes)"
}

wait_app_exit() {
    local timeout=${1:-15} start=$SECONDS
    while kill -0 "$APP_PID" 2>/dev/null; do
        if [ $((SECONDS - start)) -ge "$timeout" ]; then
            fail "Whyfy did not exit within ${timeout}s"
        fi
        sleep 0.1
    done
    wait "$APP_PID" 2>/dev/null || true
    APP_PID=""
}

# ---------------------------------------------------------------------------
# Phase 1: connected with whitelist [B]; drive tray menu and popover
# ---------------------------------------------------------------------------
say "== Phase 1: connected to whyfy-test-b (whitelist only B) =="
cat > "$APP_HOME/.config/whyfy/config.json" <<'JSON'
{"whitelist":["whyfy-test-b"]}
JSON
start_app phase1
wait_status "ssid: whyfy-test-b" 20
wait_status "auto switch: on" 5
title="$(tray_title)"
case "$title" in
    '∞ off'|'∞ ?'|'') fail "unexpected tray title while connected: '$title'" ;;
esac
say "tray title: $title"
assert_menu 1 1 1

menu_click 1
wait_window_visible 10
screenshot live-connected

say "-- tray menu: Scan now"
menu_click 2
wait_log "manual scan requested" 10
say "-- tray menu: Auto switch off and on"
menu_click 3
wait_status "auto switch: off" 10
wait_log "auto switch turned off" 10
assert_menu 0 1 1
menu_click 3
wait_status "auto switch: on" 10
wait_log "auto switch turned on" 10
assert_menu 1 1 1

say "-- popover: Scan now"
before="$(log_count "manual scan requested")"
click_popover scan
for _ in $(seq 1 100); do
    [ "$(log_count "manual scan requested")" -gt "$before" ] && break
    sleep 0.1
done
[ "$(log_count "manual scan requested")" -gt "$before" ] || fail "popover Scan now did not request a scan"

say "-- popover: Auto switch off and on"
click_popover auto
wait_status "auto switch: off" 10
wait_log "auto switch turned off" 10
click_popover auto
wait_status "auto switch: on" 10

say "-- popover: Reconnect (joins strongest allowed = whyfy-test-b)"
before="$(log_count "manual reconnect requested")"
click_popover reconnect
for _ in $(seq 1 100); do
    [ "$(log_count "manual reconnect requested")" -gt "$before" ] && break
    sleep 0.1
done
[ "$(log_count "manual reconnect requested")" -gt "$before" ] || fail "popover Reconnect was not requested"
wait_log "manual reconnect: joining whyfy-test-b" 20
wait_log "manual reconnect joined whyfy-test-b" 30
wait_status "ssid: whyfy-test-b" 5

say "-- popover: Start at login on and off"
autostart="$APP_HOME/.config/autostart/whyfy.desktop"
click_popover login
for _ in $(seq 1 100); do [ -f "$autostart" ] && break; sleep 0.1; done
[ -f "$autostart" ] || fail "popover Start at login did not create autostart entry"
grep -qF "Exec=\"$WHYFY_BIN\"" "$autostart" || { cat "$autostart" >&2; fail "autostart entry does not point at $WHYFY_BIN"; }
click_popover login
for _ in $(seq 1 100); do [ ! -e "$autostart" ] && break; sleep 0.1; done
[ ! -e "$autostart" ] || fail "popover Start at login did not remove autostart entry"

say "-- popover: Quit"
screenshot live-connected-before-quit
click_popover quit
wait_app_exit 15
wait_log "whyfy stopped" 5
[ ! -e "$STATUS_FILE" ] || fail "status file remained after popover Quit"
wait_window_hidden 5

# ---------------------------------------------------------------------------
# Phase 2: default config; auto-switch B -> A, Wi-Fi off, idle measurement,
# tray Quit
# ---------------------------------------------------------------------------
say "== Phase 2: default config, auto-switch whyfy-test-b -> whyfy-test-a =="
rm -f "$APP_HOME/.config/whyfy/config.json"
start_app phase2
wait_status "ssid: whyfy-test-b" 20
wait_status "auto switch: on" 5
menu_click 1
wait_window_visible 10

baseline_wid="$(window_id)"
[ -n "$baseline_wid" ] || fail "popover missing before switching screenshot"
import -window "$baseline_wid" "$WORK/switching-baseline.png"
chip_sig() {
    convert "$1" -crop 140x36+200+8 +repage rgb:- 2>/dev/null | sha256sum | cut -d' ' -f1
}
baseline_sig="$(chip_sig "$WORK/switching-baseline.png")"
rows_shown=0
for _ in $(seq 1 400); do
    if grep -qF 'switching to whyfy-test-a' "$LOG_FILE" 2>/dev/null; then
        break
    fi
    wid="$(window_id)"
    [ -n "$wid" ] || fail "popover disappeared while waiting for switching content"
    import -window "$wid" "$WORK/switching-poll.png"
    poll_sig="$(chip_sig "$WORK/switching-poll.png")"
    if [ "$poll_sig" != "$baseline_sig" ]; then
        cp "$WORK/switching-poll.png" "$SHOTS/live-switching.png"
        rows_shown=1
        say "screenshot: $SHOTS/live-switching.png ($(stat -c%s "$SHOTS/live-switching.png") bytes)"
        break
    fi
    sleep 0.2
done
[ "$rows_shown" -eq 1 ] || fail "did not catch the switching-soon state before the join"
wait_log "switching to whyfy-test-a" 40
wait_log "switched to whyfy-test-a" 40
wait_status "ssid: whyfy-test-a" 10
say "-- auto switch reached whyfy-test-a"
screenshot live-connected-a

say "-- Wi-Fi off (nmcli radio wifi off)"
nmcli radio wifi off >/dev/null
WIFI_OFF=1
wait_status "power: off" 15
wait_title_equals "∞ off" 15
sleep 0.5
screenshot live-wifi-off
assert_menu 1 0 1
say "-- Wi-Fi off: tray menu has Scan now disabled and Auto switch still shows its setting"

say "-- Wi-Fi on again"
nmcli radio wifi on >/dev/null
WIFI_OFF=0
wait_status "power: on" 15
wait_status "ssid: whyfy-test-a" 45
say "-- reconnected to whyfy-test-a after Wi-Fi came back"

say "-- turning Auto switch off for the idle measurements (connected, monitoring only)"
menu_click 3
wait_status "auto switch: off" 10
wait_log "auto switch turned off" 10

say "-- closing the popover with tray Open"
menu_click 1
wait_window_hidden 10
wait_status "ssid: whyfy-test-a" 5
[ -z "$(window_id)" ] || fail "popover still visible before idle measurement"

cpu_ticks() { awk '{print $14 + $15}' "/proc/$1/stat"; }
mem_kib() { awk -v key="$2" '$1 == key ":" {print $2}' "/proc/$1/status"; }
check_le() {
    local state=$1 name=$2 value=$3 limit=$4
    awk -v v="$value" -v l="$limit" 'BEGIN { exit !(v <= l) }' || \
        fail "idle limit exceeded: state=${state} ${name}=${value} limit=${limit}"
}

# Limits are about three times the measured values over 120 s per state after
# PR #4's idle CPU fix (see idle-metrics.txt in the CI artifact):
#   connected    cpu 0.033% rss 81820 KiB session 2 sys 273 nm 113
#   disconnected cpu 0.017% rss 81832 KiB session 2 sys 369 nm 83
#   wifi-off     cpu 0.017% rss 81836 KiB session 2 sys 200 nm 83
#   no-adapter   cpu 0.017% rss 81840 KiB session 2 sys 175 nm 70
declare -A CPU_LIMIT=(
    [connected]=0.10
    [disconnected]=0.05
    [wifi-off]=0.05
    [no-adapter]=0.05
)
declare -A RSS_LIMIT=(
    [connected]=245760
    [disconnected]=245760
    [wifi-off]=245760
    [no-adapter]=245760
)
declare -A SESSION_RATE=(
    [connected]=0.05
    [disconnected]=0.05
    [wifi-off]=0.05
    [no-adapter]=0.05
)
declare -A SYSTEM_RATE=(
    [connected]=6.8
    [disconnected]=9.2
    [wifi-off]=5.0
    [no-adapter]=4.3
)
declare -A NM_RATE=(
    [connected]=2.8
    [disconnected]=2.0
    [wifi-off]=2.0
    [no-adapter]=1.7
)

measure_idle() {
    local state=$1
    local metrics="$OUT/idle-${state}.txt"
    local clk_tck cpu_before cpu_after rss_after hwm_after t0 t1 elapsed delta_cpu cpu_pct
    local session_msgs system_msgs nm_calls nm_request_scan nm_ap_props nm_other
    local session_limit system_limit nm_limit
    kill -0 "$APP_PID" 2>/dev/null || fail "[$state] Whyfy not running before idle measurement"
    [ -z "$(window_id)" ] || fail "[$state] popover visible before idle measurement"
    clk_tck="$(getconf CLK_TCK)"
    cpu_before="$(cpu_ticks "$APP_PID")"
    timeout "$IDLE_SECONDS" dbus-monitor --session > "$OUT/idle-${state}-session-dbus.log" 2>&1 &
    local sbus_pid=$!
    timeout "$IDLE_SECONDS" dbus-monitor --system > "$OUT/idle-${state}-system-dbus.log" 2>&1 &
    local wbus_pid=$!
    t0="$(date +%s)"
    sleep "$IDLE_SECONDS"
    wait "$sbus_pid" 2>/dev/null || true
    wait "$wbus_pid" 2>/dev/null || true
    t1="$(date +%s)"
    kill -0 "$APP_PID" 2>/dev/null || fail "[$state] Whyfy exited during idle measurement"
    [ -z "$(window_id)" ] || fail "[$state] popover became visible during idle measurement"
    cpu_after="$(cpu_ticks "$APP_PID")"
    rss_after="$(mem_kib "$APP_PID" VmRSS)"
    hwm_after="$(mem_kib "$APP_PID" VmHWM)"
    elapsed=$((t1 - t0))
    [ "$elapsed" -gt 0 ] || elapsed=1
    delta_cpu=$((cpu_after - cpu_before))
    cpu_pct="$(awk -v d="$delta_cpu" -v c="$clk_tck" -v t="$elapsed" 'BEGIN { printf "%.3f", 100.0 * d / c / t }')"
    session_msgs="$(grep -cE '^(method call|method return|signal|error) ' "$OUT/idle-${state}-session-dbus.log" || true)"
    system_msgs="$(grep -cE '^(method call|method return|signal|error) ' "$OUT/idle-${state}-system-dbus.log" || true)"
    nm_calls="$(grep -E '^method call ' "$OUT/idle-${state}-system-dbus.log" | grep -c 'destination=org.freedesktop.NetworkManager' || true)"
    nm_request_scan="$(grep -E '^method call .*destination=org\.freedesktop\.NetworkManager.*member=RequestScan$' "$OUT/idle-${state}-system-dbus.log" | wc -l | tr -d ' ' || true)"
    nm_ap_props="$(grep -E '^method call .*destination=org\.freedesktop\.NetworkManager.*path=/org/freedesktop/NetworkManager/AccessPoint/.*member=(Get|GetAll)$' "$OUT/idle-${state}-system-dbus.log" | wc -l | tr -d ' ' || true)"
    nm_other=$((nm_calls - nm_request_scan - nm_ap_props))
    session_limit="$(awk -v r="${SESSION_RATE[$state]}" -v t="$elapsed" 'BEGIN { printf "%.0f", r * t }')"
    system_limit="$(awk -v r="${SYSTEM_RATE[$state]}" -v t="$elapsed" 'BEGIN { printf "%.0f", r * t }')"
    nm_limit="$(awk -v r="${NM_RATE[$state]}" -v t="$elapsed" 'BEGIN { printf "%.0f", r * t }')"
    {
        echo "idle.state=${state}"
        echo "idle.auto_switch=off"
        echo "idle.seconds=${elapsed}"
        echo "idle.popover_visible=0"
        echo "idle.app_alive=1"
        echo "idle.cpu_ticks=${delta_cpu}"
        echo "idle.cpu_percent=${cpu_pct}"
        echo "idle.rss_kib=${rss_after}"
        echo "idle.peak_rss_kib=${hwm_after}"
        echo "idle.session_bus_messages=${session_msgs}"
        echo "idle.system_bus_messages=${system_msgs}"
        echo "idle.system_nm_method_calls=${nm_calls}"
        echo "idle.system_nm_request_scan_calls=${nm_request_scan}"
        echo "idle.system_nm_access_point_property_calls=${nm_ap_props}"
        echo "idle.system_nm_other_calls=${nm_other}"
        echo "idle.limit.cpu_percent=${CPU_LIMIT[$state]}"
        echo "idle.limit.rss_kib=${RSS_LIMIT[$state]}"
        echo "idle.limit.session_bus_messages=${session_limit}"
        echo "idle.limit.system_bus_messages=${system_limit}"
        echo "idle.limit.system_nm_method_calls=${nm_limit}"
    } > "$metrics"
    cat "$metrics" | tee -a "$OUT/idle-metrics.txt"
    check_le "$state" cpu_percent "$cpu_pct" "${CPU_LIMIT[$state]}"
    check_le "$state" rss_kib "$rss_after" "${RSS_LIMIT[$state]}"
    check_le "$state" session_bus_messages "$session_msgs" "$session_limit"
    check_le "$state" system_bus_messages "$system_msgs" "$system_limit"
    check_le "$state" system_nm_method_calls "$nm_calls" "$nm_limit"
    say "-- idle $state within limits"
}

wait_status_optional() {
    local pattern=$1 timeout=${2:-15} start=$SECONDS
    while ! grep -qF -- "$pattern" "$STATUS_FILE" 2>/dev/null; do
        if [ $((SECONDS - start)) -ge "$timeout" ]; then
            return 1
        fi
        sleep 0.1
    done
    return 0
}

: > "$OUT/idle-metrics.txt"
say "== idle measurements: ${IDLE_SECONDS}s each in four states, popover closed, enforced limits =="

say "-- idle state 1/4: connected to whyfy-test-a (Auto switch off)"
measure_idle connected
wait_status "ssid: whyfy-test-a" 5

say "-- idle state 2/4: disconnected (Auto switch off, Wi-Fi on)"
nmcli device disconnect "$CLIENT" >/dev/null 2>&1 || true
disconnected=0
for _ in $(seq 1 200); do
    if grep -q '^power: on$' "$STATUS_FILE" 2>/dev/null && ! grep -q '^ssid:' "$STATUS_FILE" 2>/dev/null; then
        disconnected=1
        break
    fi
    sleep 0.1
done
[ "$disconnected" -eq 1 ] || { [ -f "$STATUS_FILE" ] && cat "$STATUS_FILE" >&2 || true; fail "app did not reach disconnected state"; }
measure_idle disconnected

say "-- idle state 3/4: Wi-Fi off"
nmcli radio wifi off >/dev/null
WIFI_OFF=1
wait_status "power: off" 15
wait_title_equals "∞ off" 15
measure_idle wifi-off

say "-- idle state 4/4: without adapter (remove $CLIENT)"
ip link set "$CLIENT" down 2>/dev/null || true
if iw dev "$CLIENT" info >/dev/null 2>&1; then
    iw dev "$CLIENT" del || fail "could not delete client interface $CLIENT"
fi
say "removed $CLIENT; wlan interfaces now: $(iw dev | awk '$1=="Interface" {printf "%s ", $2}')"
if ! wait_status_optional "power: unavailable" 20; then
    say "adapter removal did not update the app in time; stopping NetworkManager service"
    systemctl stop NetworkManager.service 2>/dev/null || pkill -x NetworkManager 2>/dev/null || true
    wait_status "power: unavailable" 20
fi
wait_log "Wi-Fi unavailable" 10
wait_title_equals "∞ ?" 10
measure_idle no-adapter

say "-- popover shows Wi-Fi unavailable after the idle measurement"
menu_click 1
wait_window_visible 10
screenshot live-wifi-unavailable
assert_menu 0 0 1
menu_click 1
wait_window_hidden 10

say "-- tray menu: Quit"
menu_click 4
wait_app_exit 15
wait_log "whyfy stopped" 5
[ ! -e "$STATUS_FILE" ] || fail "status file remained after tray Quit"

cp "$LOG_FILE" "$OUT/app.log" 2>/dev/null || true
say "LIVE UI PROOF PASSED (simulated radios, real NetworkManager, installed $WHYFY_BIN, tray host, Xvfb)"
