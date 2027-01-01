#!/usr/bin/env bash
# Proof for the Linux packages on Ubuntu 24.04 (run under Xvfb and a session
# bus as an unprivileged user):
#   dbus-run-session -- xvfb-run -a -s "-screen 0 1280x1024x24" \
#       bash native/linux/tests/test_packages.sh dist/linux
#
# Installs the .deb with apt (synthetic older package first, then upgrade),
# validates desktop entry and lintian, starts the installed app against the
# MOCKED NetworkManager D-Bus service for --status/--scan/second start/login,
# then does the same for the tarball install/uninstall scripts as a normal
# user, and checks uninstall leaves only user data.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
PKG_DIR="$(cd "${1:-$ROOT/dist/linux}" && pwd)"
VERSION="$(tr -d '\r\n' < "$ROOT/VERSION")"
TARBALL="$PKG_DIR/whyfy-${VERSION}-linux-x64.tar.gz"
DEB="$PKG_DIR/whyfy_${VERSION}_amd64.deb"
HERE="$ROOT/native/linux/tests"

say() { printf '%s\n' "$*"; }
fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }
expect_contains() {
    local file=$1 text=$2 what=$3
    grep -qF -- "$text" "$file" || { echo "--- $file" >&2; cat "$file" >&2; fail "$what"; }
}
expect_status_contains() {
    local file=$1 text=$2 what=$3
    grep -qF -- "$text" "$file" || { echo "--- $file" >&2; cat "$file" >&2; fail "$what"; }
}
expect_absent() {
    local path=$1 what=$2
    [ ! -e "$path" ] || fail "$what (still exists: $path)"
}
expect_present() {
    local path=$1 what=$2
    [ -e "$path" ] || fail "$what (missing: $path)"
}
run_sudo() {
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    else
        sudo -H "$@"
    fi
}

[ "$(id -u)" -ne 0 ] || fail "run this proof as a normal (non-root) user; the tarball scripts must never need root."
[ -n "${DISPLAY:-}" ] || fail "DISPLAY is not set; run under xvfb-run."
[ -n "${DBUS_SESSION_BUS_ADDRESS:-}" ] || fail "no session bus; run under dbus-run-session."
for f in "$TARBALL" "$DEB" "${TARBALL}.sha256" "${DEB}.sha256" "$ROOT/VERSION"; do
    expect_present "$f" "package input"
done
for tool in apt-get dpkg-query dpkg-deb desktop-file-validate lintian xvfb-run dbus-daemon python3 timeout sha256sum; do
    command -v "$tool" >/dev/null 2>&1 || fail "missing tool: $tool"
done

say "== package checksums (version $VERSION) =="
(cd "$PKG_DIR" && sha256sum -c "$(basename "$TARBALL").sha256" "$(basename "$DEB").sha256")

WORK="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-pkg-proof.XXXXXX")"
MOCK_PID=""
MOCK_DBUS_PID=""
APP_PID=""
cleanup() {
    if [ -n "$APP_PID" ] && kill -0 "$APP_PID" 2>/dev/null; then
        kill "$APP_PID" 2>/dev/null || true
        wait "$APP_PID" 2>/dev/null || true
    fi
    if [ -n "$MOCK_PID" ] && kill -0 "$MOCK_PID" 2>/dev/null; then
        kill "$MOCK_PID" 2>/dev/null || true
        wait "$MOCK_PID" 2>/dev/null || true
    fi
    if [ -n "$MOCK_DBUS_PID" ] && kill -0 "$MOCK_DBUS_PID" 2>/dev/null; then
        kill "$MOCK_DBUS_PID" 2>/dev/null || true
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

start_mock() {
    local dir=$1
    mkdir -p "$dir"
    dbus-daemon --session --fork --print-address=1 --print-pid=1 > "$dir/dbus.info"
    local addr pid
    addr="$(sed -n '1p' "$dir/dbus.info")"
    pid="$(sed -n '2p' "$dir/dbus.info")"
    [ -n "$addr" ] && [ -n "$pid" ] || fail "private system bus did not start"
    export DBUS_SYSTEM_BUS_ADDRESS="$addr"
    MOCK_DBUS_PID="$pid"
    export WF_MOCK_OFF_FILE="$dir/wifi-off"
    export WF_MOCK_READY="$dir/mock.ready"
    export WF_MOCK_DELAY_FILE="$dir/mock-delay"
    : > "$WF_MOCK_DELAY_FILE"
    export WF_MOCK_SCAN_CONTROL="$dir/mock-scan"
    echo immediate > "$WF_MOCK_SCAN_CONTROL"
    export WF_MOCK_ACTIVATION_LOG="$dir/activations.log"
    : > "$WF_MOCK_ACTIVATION_LOG"
    export WF_MOCK_ACTIVATE_DELAY_FILE="$dir/mock-activate-delay"
    echo 0 > "$WF_MOCK_ACTIVATE_DELAY_FILE"
    export WF_MOCK_BAD_DETAILS_FILE="$dir/mock-bad-details"
    export WF_MOCK_HW_PROP_FILE="$dir/mock-hw-prop"
    python3 "$HERE/nm_mock.py" > "$dir/mock.log" 2>&1 &
    MOCK_PID=$!
    for _ in $(seq 1 100); do
        [ -f "$WF_MOCK_READY" ] && break
        if ! kill -0 "$MOCK_PID" 2>/dev/null; then
            cat "$dir/mock.log" >&2
            fail "NetworkManager mock exited early"
        fi
        sleep 0.1
    done
    [ -f "$WF_MOCK_READY" ] || { cat "$dir/mock.log" >&2; fail "NetworkManager mock did not become ready"; }
    say "MOCKED NetworkManager ready on private system bus ($dir)"
}

stop_mock() {
    if [ -n "$MOCK_PID" ] && kill -0 "$MOCK_PID" 2>/dev/null; then
        kill "$MOCK_PID" 2>/dev/null || true
        wait "$MOCK_PID" 2>/dev/null || true
    fi
    MOCK_PID=""
    if [ -n "$MOCK_DBUS_PID" ] && kill -0 "$MOCK_DBUS_PID" 2>/dev/null; then
        kill "$MOCK_DBUS_PID" 2>/dev/null || true
    fi
    MOCK_DBUS_PID=""
    unset DBUS_SYSTEM_BUS_ADDRESS WF_MOCK_READY WF_MOCK_OFF_FILE WF_MOCK_DELAY_FILE \
          WF_MOCK_SCAN_CONTROL WF_MOCK_ACTIVATION_LOG WF_MOCK_ACTIVATE_DELAY_FILE \
          WF_MOCK_BAD_DETAILS_FILE WF_MOCK_HW_PROP_FILE
}

# Exercise the installed binary under Xvfb/session bus with the MOCKED
# NetworkManager: --status, --scan, second start, start at login on and off.
exercise_app() {
    local label=$1 bin=$2 home=$3 leave_login_on=${4:-0}
    local run="$WORK/run-$label"
    mkdir -p "$home/.config/whyfy" "$home/.local/state" "$run/cache"
    chmod 700 "$run"
    if [ ! -f "$home/.config/whyfy/config.json" ]; then
        cat > "$home/.config/whyfy/config.json" <<'JSON'
{"whitelist":["whyfy-test-b"],"scan_interval":"1s","confirm_scans":1}
JSON
    fi
    local status_file="$home/.local/state/whyfy/status.txt"
    local log_file="$home/.local/state/whyfy/logs/whyfy.log"
    start_mock "$run/mock"

    say "-- [$label] starting installed Whyfy: $bin (MOCKED NetworkManager)"
    (
        export HOME="$home"
        export XDG_CONFIG_HOME="$home/.config"
        export XDG_STATE_HOME="$home/.local/state"
        export XDG_RUNTIME_DIR="$run"
        export XDG_CACHE_HOME="$run/cache"
        exec "$bin"
    ) > "$run/app.out" 2>&1 &
    APP_PID=$!
    local ready=0
    for _ in $(seq 1 300); do
        if ! kill -0 "$APP_PID" 2>/dev/null; then
            cat "$run/app.out" >&2 || true
            fail "[$label] Whyfy exited before writing status"
        fi
        if [ -f "$status_file" ] && grep -q '^ssid: whyfy-test-b$' "$status_file"; then
            ready=1
            break
        fi
        sleep 0.1
    done
    [ "$ready" -eq 1 ] || {
        cat "$run/app.out" >&2 || true
        [ -f "$status_file" ] && cat "$status_file" >&2 || true
        fail "[$label] installed Whyfy did not connect to whyfy-test-b (mock)"
    }
    say "-- [$label] app connected to whyfy-test-b (status file written)"

    local cli=(env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_STATE_HOME="$home/.local/state" XDG_RUNTIME_DIR="$run" XDG_CACHE_HOME="$run/cache" "$bin")
    "${cli[@]}" --version > "$run/version.out"
    expect_contains "$run/version.out" "whyfy ${VERSION} (Blood)" "[$label] --version matches VERSION"

    timeout 5 "${cli[@]}" --status > "$run/status.out"
    cat "$run/status.out"
    expect_status_contains "$run/status.out" "permission: authorized" "[$label] --status permission"
    expect_status_contains "$run/status.out" "power: on" "[$label] --status power"
    expect_status_contains "$run/status.out" "ssid: whyfy-test-b" "[$label] --status ssid"
    expect_status_contains "$run/status.out" "auto switch: on" "[$label] --status auto"

    timeout 25 "${cli[@]}" --scan > "$run/scan.out"
    cat "$run/scan.out"
    expect_contains "$run/scan.out" "whyfy-test-a" "[$label] --scan lists whyfy-test-a"
    expect_contains "$run/scan.out" "whyfy-test-b" "[$label] --scan lists whyfy-test-b"
    grep -Eq '[0-9]+ dBm' "$run/scan.out" || fail "[$label] --scan did not print dBm"
    say "-- [$label] --status and --scan work"

    timeout 5 "${cli[@]}" > "$run/second.out" 2>&1
    local second_rc=$?
    [ "$second_rc" -eq 0 ] || { cat "$run/second.out" >&2; fail "[$label] second start exited $second_rc"; }
    kill -0 "$APP_PID" || fail "[$label] first instance died when a second start ran"
    say "-- [$label] second start exited cleanly while the first kept running"

    local autostart="$home/.config/autostart/whyfy.desktop"
    "${cli[@]}" --enable-login > "$run/login-on.out"
    cat "$run/login-on.out"
    expect_present "$autostart" "[$label] --enable-login creates autostart entry"
    grep -q '^\[Desktop Entry\]$' "$autostart" || fail "[$label] autostart entry has no Desktop Entry header"
    grep -qF -- "Exec=\"$bin\"" "$autostart" || {
        cat "$autostart" >&2
        fail "[$label] autostart entry does not point at installed binary $bin"
    }
    "${cli[@]}" --disable-login > "$run/login-off.out"
    cat "$run/login-off.out"
    expect_absent "$autostart" "[$label] --disable-login removes autostart entry"
    if [ "$leave_login_on" = "1" ]; then
        "${cli[@]}" --enable-login > "$run/login-final-on.out"
        expect_present "$autostart" "[$label] start at login left on for removal check"
    fi
    say "-- [$label] start at login on and off work"

    expect_present "$log_file" "[$label] log written under state dir"
    grep -q 'whyfy starting' "$log_file" || fail "[$label] log missing 'whyfy starting'"
    kill "$APP_PID" 2>/dev/null || true
    wait "$APP_PID" 2>/dev/null || true
    APP_PID=""
    stop_mock
}

# ---- .deb: synthetic older -> apt upgrade -> validate -> exercise -> remove -
DEB_HOME="$WORK/deb-home"
mkdir -p "$DEB_HOME/.config/whyfy"
cat > "$DEB_HOME/.config/whyfy/config.json" <<'JSON'
{"whitelist":["whyfy-test-b"],"scan_interval":"1s","confirm_scans":1}
JSON
cp "$DEB_HOME/.config/whyfy/config.json" "$WORK/deb-config.before"

# There is no published Linux 24.04 package to upgrade from yet. Build a
# synthetic older package with the same payload and a lowered Debian Version.
major="${VERSION%%.*}"
rest="${VERSION#*.}"
minor="${rest%%.*}"
patch="${rest#*.}"
if [ "$rest" = "$VERSION" ]; then
    older_version="${VERSION}~older"
elif [ "$patch" = "$rest" ]; then
    older_version="${VERSION}~older"
elif [ "$patch" -gt 0 ] 2>/dev/null; then
    older_version="${major}.${minor}.$((patch - 1))"
else
    older_version="${VERSION}~older"
fi
dpkg --compare-versions "$older_version" lt "$VERSION" || older_version="${VERSION}~older"
say "== .deb: synthetic older version $older_version (same payload) installed with apt, then upgraded to $VERSION =="
olddeb="$WORK/whyfy_${older_version}_amd64.deb"
dpkg-deb -R "$DEB" "$WORK/olddeb"
sed -i "s/^Version: .*/Version: ${older_version}/" "$WORK/olddeb/DEBIAN/control"
dpkg-deb --root-owner-group --build "$WORK/olddeb" "$olddeb" >/dev/null
run_sudo apt-get update -qq
run_sudo apt-get install -y "$olddeb"
installed_old="$(dpkg-query -W -f='${Version}' whyfy)"
[ "$installed_old" = "$older_version" ] || fail "older package not installed (got $installed_old)"
run_sudo apt-get install -y "$DEB"
installed_new="$(dpkg-query -W -f='${Version}' whyfy)"
[ "$installed_new" = "$VERSION" ] || fail "apt upgrade did not install $VERSION (got $installed_new)"
cmp -s "$DEB_HOME/.config/whyfy/config.json" "$WORK/deb-config.before" || \
    fail ".deb upgrade changed user config"
say "-- .deb apt upgrade $older_version -> $installed_new preserved user config"

say "== .deb: Depends includes GDK and NetworkManager =="
deb_depends="$(dpkg-deb -f "$DEB" Depends)"
printf '%s\n' "$deb_depends" | grep -qF 'libgdk-3-0' || fail "Depends missing GDK library: $deb_depends"
printf '%s\n' "$deb_depends" | grep -qF 'network-manager' || fail "Depends missing network-manager: $deb_depends"
say "-- Depends: $deb_depends"

say "== .deb: installed files, desktop-file-validate, lintian =="
expect_present /usr/bin/whyfy ".deb installs /usr/bin/whyfy"
expect_present /usr/share/applications/whyfy.desktop ".deb installs desktop entry"
expect_present /usr/share/icons/hicolor/scalable/apps/whyfy.svg ".deb installs scalable icon"
expect_present /usr/share/icons/hicolor/256x256/apps/whyfy.png ".deb installs PNG icon"
expect_present /usr/share/doc/whyfy/copyright ".deb installs copyright file"
dpkg-deb -c "$DEB" | grep -q 'usr/share/man/man1/whyfy.1.gz' || fail ".deb archive contains man page"
/usr/bin/whyfy --version | grep -qF "whyfy ${VERSION} (Blood)" || fail "installed --version mismatch"
desktop-file-validate /usr/share/applications/whyfy.desktop
say "desktop-file-validate: clean"
lintian --tag-display-limit 0 "$DEB" > "$WORK/lintian.out" 2>&1
if grep -Eq '^[EW]: ' "$WORK/lintian.out"; then
    cat "$WORK/lintian.out" >&2
    fail "lintian reported tags"
fi
cat "$WORK/lintian.out"
say "lintian: clean (no errors or warnings)"

say "== .deb: deb-specific readme, copyright and man page paths =="
dpkg-deb -x "$DEB" "$WORK/deb-extracted"
deb_readme="$WORK/deb-extracted/usr/share/doc/whyfy/README.txt"
deb_copyright="$WORK/deb-extracted/usr/share/doc/whyfy/copyright"
deb_man_gz="$WORK/deb-extracted/usr/share/man/man1/whyfy.1.gz"
deb_man="$WORK/deb-man.txt"
expect_present "$deb_readme" "deb archive contains README.txt"
expect_present "$deb_copyright" "deb archive contains copyright file"
expect_contains "$deb_copyright" "Copyright: 2026 inuoshios" "deb copyright has the MIT copyright line"
expect_contains "$deb_copyright" "License: Expat" "deb copyright uses Expat"
expect_contains "$deb_copyright" "Permission is hereby granted, free of charge" "deb copyright has the MIT permission text"
expect_contains "$deb_copyright" 'THE SOFTWARE IS PROVIDED "AS IS"' "deb copyright has the MIT warranty disclaimer"
expect_present "$deb_man_gz" "deb archive contains man page"
gzip -dc "$deb_man_gz" > "$deb_man"
grep -qF '/usr/bin/whyfy' "$deb_readme" || fail "deb readme does not name /usr/bin/whyfy"
grep -qF '/usr/share/doc/whyfy/config.example.json' "$deb_readme" || fail "deb readme does not name its config example path"
grep -qF 'apt remove' "$deb_readme" || fail "deb readme does not mention apt remove"
grep -qF '~/.local/bin/whyfy' "$deb_readme" && fail "deb readme still has the tarball binary path"
grep -qF '/usr/bin/whyfy' "$deb_man" || fail "deb man page does not name /usr/bin/whyfy"
grep -qF '/usr/share/doc/whyfy/config.example.json' "$deb_man" || fail "deb man page does not name its config example path"
grep -qF 'apt remove' "$deb_man" || fail "deb man page does not mention apt remove"
say "-- deb README and man page use the installed /usr/bin, /usr/share/doc and apt paths"

exercise_app deb /usr/bin/whyfy "$DEB_HOME" 1
autostart_deb="$DEB_HOME/.config/autostart/whyfy.desktop"
expect_present "$autostart_deb" "start at login entry exists before remove"
grep -qF 'TryExec=/usr/bin/whyfy' "$autostart_deb" || {
    cat "$autostart_deb" >&2
    fail "autostart entry before remove has no TryExec"
}

say "== .deb: apt remove keeps start at login entry valid for skip/reinstall =="
run_sudo apt-get remove -y whyfy
expect_absent /usr/bin/whyfy "apt remove removes binary"
expect_absent /usr/share/applications/whyfy.desktop "apt remove removes desktop entry"
expect_absent /usr/share/icons/hicolor/scalable/apps/whyfy.svg "apt remove removes scalable icon"
expect_absent /usr/share/icons/hicolor/256x256/apps/whyfy.png "apt remove removes PNG icon"
expect_absent /usr/share/man/man1/whyfy.1.gz "apt remove removes man page"
expect_present "$autostart_deb" "apt remove leaves the user autostart entry in place"
grep -qF 'TryExec=/usr/bin/whyfy' "$autostart_deb" || fail "autostart entry lost TryExec after remove"
python3 "$HERE/check_desktop_entry.py" --missing "$autostart_deb"
cmp -s "$DEB_HOME/.config/whyfy/config.json" "$WORK/deb-config.before" || \
    fail "apt remove changed user config"
expect_present "$DEB_HOME/.local/state/whyfy/logs/whyfy.log" "apt remove kept user logs"
say "-- .deb removed while start at login is on: TryExec makes GIO skip the entry"

say "== .deb: reinstall makes the start at login entry work again =="
run_sudo apt-get install -y "$DEB"
expect_present /usr/bin/whyfy "reinstall restores /usr/bin/whyfy"
/usr/bin/whyfy --version | grep -qF "whyfy ${VERSION} (Blood)" || fail "reinstalled --version mismatch"
python3 "$HERE/check_desktop_entry.py" "$autostart_deb" /usr/bin/whyfy /usr/bin/whyfy
env HOME="$DEB_HOME" XDG_CONFIG_HOME="$DEB_HOME/.config" \
    XDG_STATE_HOME="$DEB_HOME/.local/state" XDG_RUNTIME_DIR="$WORK/deb-run" \
    XDG_CACHE_HOME="$WORK/deb-cache" /usr/bin/whyfy --disable-login > "$WORK/login-off2.out"
expect_absent "$autostart_deb" "reinstalled --disable-login removes autostart entry"
say "-- reinstall restored the autostart entry; start at login can be turned off again"

say "== .deb: final apt remove leaves only user data =="
run_sudo apt-get remove -y whyfy
expect_absent /usr/bin/whyfy "final apt remove removes binary"
cmp -s "$DEB_HOME/.config/whyfy/config.json" "$WORK/deb-config.before" || \
    fail "final apt remove changed user config"
expect_present "$DEB_HOME/.local/state/whyfy/logs/whyfy.log" "final apt remove kept user logs"
# Anything left in the test home must be user data under .config/whyfy or .local/state/whyfy.
unexpected="$(find "$DEB_HOME" -type f | grep -Ev "^${DEB_HOME}/\.config/whyfy/|^${DEB_HOME}/\.local/state/whyfy/" || true)"
[ -z "$unexpected" ] || { echo "$unexpected" >&2; fail "unexpected files left after .deb remove"; }
say "-- .deb removed; only user config/state data remains"

# ---- tarball: install twice, exercise, uninstall twice, non-root -----------
say "== tarball: extract and install twice as uid $(id -u) (no root) =="
TAR_HOME="$WORK/tar-home"
mkdir -p "$TAR_HOME/.config/whyfy"
cat > "$TAR_HOME/.config/whyfy/config.json" <<'JSON'
{"whitelist":["whyfy-test-b"],"scan_interval":"1s","confirm_scans":1}
JSON
cp "$TAR_HOME/.config/whyfy/config.json" "$WORK/tar-config.before"
expect_present "$TARBALL" "tarball"
mkdir -p "$WORK/tar-extract"
tar -xzf "$TARBALL" -C "$WORK/tar-extract"
tar_dir="$WORK/tar-extract/whyfy-${VERSION}-linux-x64"
for rel in LICENSE bin/whyfy share/applications/whyfy.desktop \
           share/icons/hicolor/scalable/apps/whyfy.svg \
           share/icons/hicolor/256x256/apps/whyfy.png \
           share/doc/whyfy/config.example.json README.txt install.sh uninstall.sh share/man/man1/whyfy.1; do
    expect_present "$tar_dir/$rel" "tarball contains $rel"
done
cmp -s "$tar_dir/LICENSE" "$ROOT/LICENSE" || fail "tarball LICENSE differs from repository LICENSE"
"$tar_dir/bin/whyfy" --version | grep -qF "whyfy ${VERSION} (Blood)" || fail "tarball --version mismatch"

say "== tarball: install.sh checks the bundled binary before installing =="
broken_tar="$WORK/tar-broken"
cp -R "$tar_dir" "$broken_tar"
printf '#!/bin/sh\necho "simulated missing library" >&2\nexit 127\n' > "$broken_tar/bin/whyfy"
chmod 0755 "$broken_tar/bin/whyfy"
broken_home="$WORK/broken-home"
mkdir -p "$broken_home"
if (
    export HOME="$broken_home"
    export XDG_CONFIG_HOME="$broken_home/.config"
    export XDG_DATA_HOME="$broken_home/.local/share"
    export XDG_STATE_HOME="$broken_home/.local/state"
    "$broken_tar/install.sh"
) > "$WORK/broken-install.out" 2>&1; then
    fail "install.sh installed a binary whose --version fails"
fi
grep -qF 'supported systems:' "$WORK/broken-install.out" || {
    cat "$WORK/broken-install.out" >&2
    fail "failed --version preflight did not list supported systems"
}
grep -qF 'Ubuntu 22.04' "$WORK/broken-install.out" || fail "supported systems message missing Ubuntu 22.04"
expect_absent "$broken_home/.local/bin/whyfy" "failed --version preflight installs nothing"
say "-- install.sh runs --version before installing and stops with supported systems on failure"

say "== tarball: install.sh and uninstall.sh refuse to run as root =="
root_home="$WORK/root-home"
mkdir -p "$root_home"
if run_sudo env HOME="$root_home" XDG_CONFIG_HOME="$root_home/.config" \
    XDG_DATA_HOME="$root_home/.local/share" "$tar_dir/install.sh" > "$WORK/root-install.out" 2>&1; then
    fail "install.sh succeeded as root"
fi
grep -qi 'root' "$WORK/root-install.out" || { cat "$WORK/root-install.out" >&2; fail "root refusal message missing"; }
[ ! -e "$root_home/.local/bin/whyfy" ] || fail "root install created files"
if run_sudo env HOME="$root_home" XDG_CONFIG_HOME="$root_home/.config" \
    XDG_DATA_HOME="$root_home/.local/share" "$tar_dir/uninstall.sh" > "$WORK/root-uninstall.out" 2>&1; then
    fail "uninstall.sh succeeded as root"
fi
grep -qi 'root' "$WORK/root-uninstall.out" || { cat "$WORK/root-uninstall.out" >&2; fail "root refusal message missing"; }
say "-- both tarball scripts refuse root with a clear message"

for attempt in 1 2; do
    (
        export HOME="$TAR_HOME"
        export XDG_CONFIG_HOME="$TAR_HOME/.config"
        export XDG_DATA_HOME="$TAR_HOME/.local/share"
        export XDG_STATE_HOME="$TAR_HOME/.local/state"
        "$tar_dir/install.sh"
    )
    expect_present "$TAR_HOME/.local/bin/whyfy" "tarball installs ~/.local/bin/whyfy (run $attempt)"
    expect_present "$TAR_HOME/.local/share/applications/whyfy.desktop" "tarball installs desktop entry (run $attempt)"
    expect_present "$TAR_HOME/.local/share/icons/hicolor/scalable/apps/whyfy.svg" "tarball installs SVG icon (run $attempt)"
    expect_present "$TAR_HOME/.local/share/icons/hicolor/256x256/apps/whyfy.png" "tarball installs PNG icon (run $attempt)"
    expect_present "$TAR_HOME/.local/share/whyfy/config.example.json" "tarball installs config example (run $attempt)"
    expect_present "$TAR_HOME/.local/share/man/man1/whyfy.1" "tarball installs man page (run $attempt)"
    grep -qxF "Exec=\"$TAR_HOME/.local/bin/whyfy\"" \
        "$TAR_HOME/.local/share/applications/whyfy.desktop" || \
        fail "installed tarball desktop entry has no exact quoted Exec line for ~/.local/bin/whyfy"
    cmp -s "$TAR_HOME/.config/whyfy/config.json" "$WORK/tar-config.before" || \
        fail "tarball install $attempt changed user config"
done
desktop-file-validate "$TAR_HOME/.local/share/applications/whyfy.desktop"
say "desktop-file-validate (installed tarball entry): clean"
"$TAR_HOME/.local/bin/whyfy" --version | grep -qF "whyfy ${VERSION} (Blood)" || fail "installed tarball --version mismatch"
say "-- tarball install.sh ran twice as non-root; files and user config intact"

say "== tarball: desktop entry with space, &, |, $ and quotes =="
special_home="$WORK/tar home & | \$ 'q' \"dq\""
(
    export HOME="$special_home"
    export XDG_CONFIG_HOME="$special_home/.config"
    export XDG_DATA_HOME="$special_home/.local/share"
    export XDG_STATE_HOME="$special_home/.local/state"
    "$tar_dir/install.sh"
)
special_desktop="$special_home/.local/share/applications/whyfy.desktop"
desktop-file-validate "$special_desktop"
python3 "$HERE/check_desktop_entry.py" "$special_desktop" \
    "$special_home/.local/bin/whyfy" "$special_home/.local/bin/whyfy"
(
    export HOME="$special_home"
    export XDG_CONFIG_HOME="$special_home/.config"
    export XDG_DATA_HOME="$special_home/.local/share"
    export XDG_STATE_HOME="$special_home/.local/state"
    "$tar_dir/uninstall.sh" >/dev/null
)
expect_absent "$special_desktop" "special-path uninstall removes desktop entry"
say "-- GIO parsed the quoted Exec and plain TryExec for a path with space, &, |, $ and quotes"

exercise_app tarball "$TAR_HOME/.local/bin/whyfy" "$TAR_HOME"

say "== tarball: uninstall twice leaves only user data =="
for attempt in 1 2; do
    (
        export HOME="$TAR_HOME"
        export XDG_CONFIG_HOME="$TAR_HOME/.config"
        export XDG_DATA_HOME="$TAR_HOME/.local/share"
        export XDG_STATE_HOME="$TAR_HOME/.local/state"
        "$tar_dir/uninstall.sh"
    )
    expect_absent "$TAR_HOME/.local/bin/whyfy" "uninstall removes binary (run $attempt)"
    expect_absent "$TAR_HOME/.local/share/applications/whyfy.desktop" "uninstall removes desktop entry (run $attempt)"
    expect_absent "$TAR_HOME/.local/share/icons/hicolor/scalable/apps/whyfy.svg" "uninstall removes SVG icon (run $attempt)"
    expect_absent "$TAR_HOME/.local/share/icons/hicolor/256x256/apps/whyfy.png" "uninstall removes PNG icon (run $attempt)"
    expect_absent "$TAR_HOME/.local/share/whyfy/config.example.json" "uninstall removes config example (run $attempt)"
    expect_absent "$TAR_HOME/.local/share/man/man1/whyfy.1" "uninstall removes man page (run $attempt)"
    expect_absent "$TAR_HOME/.config/autostart/whyfy.desktop" "uninstall removes autostart entry (run $attempt)"
    cmp -s "$TAR_HOME/.config/whyfy/config.json" "$WORK/tar-config.before" || \
        fail "uninstall $attempt changed user config"
    expect_present "$TAR_HOME/.local/state/whyfy/logs/whyfy.log" "uninstall kept user logs"
done
unexpected="$(find "$TAR_HOME" -type f | grep -Ev "^${TAR_HOME}/\.config/whyfy/|^${TAR_HOME}/\.local/state/whyfy/" || true)"
[ -z "$unexpected" ] || { echo "$unexpected" >&2; fail "unexpected files left after tarball uninstall"; }
say "-- tarball uninstall ran twice as non-root; only user config/state data remains"

say "PACKAGE PROOF PASSED (deb apt install/upgrade/remove; tarball install/uninstall twice; MOCKED NetworkManager for app CLI)"
