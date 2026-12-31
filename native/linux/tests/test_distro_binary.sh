#!/usr/bin/env bash
# Run the Linux x64 release binary in clean distribution containers with the
# runtime libraries, Xvfb, a session bus and the MOCKED NetworkManager service.
# Every listed distribution must match its expected result; there is one
# expected-results table below. --version, --status and --scan must pass.
#
# Usage: native/linux/tests/test_distro_binary.sh [path-to-binary] [out-file]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
BIN_ARG="${1:-$ROOT/build/whyfy}"
BIN="$(cd "$(dirname "$BIN_ARG")" && pwd)/$(basename "$BIN_ARG")"
OUT="${2:-$ROOT/build/linux-distro-results.txt}"

# Expected results in one place: image|package-manager|expected-result
# expected-result is "runs" (version, status and scan pass) or "does-not-run".
EXPECTED_RESULTS=(
    "ubuntu:22.04|deb|runs"
    "debian:12|deb|runs"
    "ubuntu:24.04|deb|runs"
    "debian:13|deb|runs"
    "fedora:latest|dnf|runs"
)
# Listed unsupported systems must not run; fail if one starts passing.
UNSUPPORTED_RESULTS=(
)

[ -x "$BIN" ] || { echo "binary not found or not executable: $BIN" >&2; exit 1; }
command -v docker >/dev/null 2>&1 || { echo "docker is required" >&2; exit 1; }

mkdir -p "$(dirname "$OUT")"
: > "$OUT"
failures=0

run_deb() {
    docker run --rm --platform linux/amd64 \
        -v "$BIN":/whyfy:ro \
        -v "$ROOT":/src:ro \
        "$1" bash -lc '
        set -euo pipefail
        export DEBIAN_FRONTEND=noninteractive
        apt-get update -qq > /tmp/whyfy-apt.log 2>&1
        apt-get install -y -qq --no-install-recommends \
            libgtk-3-0 libglib2.0-0 libsystemd0 \
            python3 python3-dbus python3-gi \
            dbus dbus-x11 xvfb xauth fonts-dejavu-core >> /tmp/whyfy-apt.log 2>&1 || {
            cat /tmp/whyfy-apt.log >&2
            exit 2
        }
        . /etc/os-release
        echo "WF_OS=${PRETTY_NAME}"
        echo "WF_GLIBC=$(ldd --version | head -n 1)"
        glib="$(dpkg-query -W -f="\${Version}" libglib2.0-0 2>/dev/null || true)"
        if [ -z "$glib" ]; then
            glib="$(dpkg-query -W -f="\${Version}" libglib2.0-0t64 2>/dev/null || true)"
        fi
        echo "WF_GLIB=${glib}"
        set +e
        dbus-run-session -- xvfb-run -a -s "-screen 0 1280x1024x24" \
            bash /src/native/linux/tests/distro_app_check.sh /whyfy /src > /tmp/whyfy-app.log 2>&1
        rc=$?
        set -e
        cat /tmp/whyfy-app.log || true
        printf "WF_RC=%s\n" "$rc"
        exit 0
    '
}

run_fedora() {
    docker run --rm --platform linux/amd64 \
        -v "$BIN":/whyfy:ro \
        -v "$ROOT":/src:ro \
        "$1" bash -lc '
        set -euo pipefail
        dnf install -y -q --setopt=install_weak_deps=False \
            gtk3 glib2 systemd-libs python3 python3-dbus python3-gobject \
            dbus-daemon xorg-x11-server-Xvfb dejavu-sans-fonts > /tmp/whyfy-dnf.log 2>&1 || {
            tail -80 /tmp/whyfy-dnf.log >&2
            exit 2
        }
        . /etc/os-release
        echo "WF_OS=${PRETTY_NAME}"
        echo "WF_GLIBC=$(ldd --version | head -n 1)"
        echo "WF_GLIB=$(rpm -q --qf "%{VERSION}-%{RELEASE}" glib2)"
        set +e
        dbus-run-session -- xvfb-run -a -s "-screen 0 1280x1024x24" \
            bash /src/native/linux/tests/distro_app_check.sh /whyfy /src > /tmp/whyfy-app.log 2>&1
        rc=$?
        set -e
        cat /tmp/whyfy-app.log || true
        printf "WF_RC=%s\n" "$rc"
        exit 0
    '
}

report_one() {
    local spec=$1 expected=$2 image kind output rc os glibc glib app_rc got result
    IFS='|' read -r image kind _ <<< "$spec"
    set +e
    if [ "$kind" = "deb" ]; then
        output="$(run_deb "$image" 2>&1)"
    else
        output="$(run_fedora "$image" 2>&1)"
    fi
    rc=$?
    set -e
    if [ "$rc" -ne 0 ]; then
        printf '%s\n' "$output" >&2
        echo "FAIL: could not set up container $image (exit $rc)" | tee -a "$OUT" >&2
        failures=$((failures + 1))
        return 0
    fi
    os="$(printf '%s\n' "$output" | sed -n 's/^WF_OS=//p' | head -n 1)"
    glibc="$(printf '%s\n' "$output" | sed -n 's/^WF_GLIBC=//p' | head -n 1)"
    glib="$(printf '%s\n' "$output" | sed -n 's/^WF_GLIB=//p' | head -n 1)"
    app_rc="$(printf '%s\n' "$output" | sed -n 's/^WF_RC=//p' | head -n 1)"
    if [ "$app_rc" = "0" ] && printf '%s\n' "$output" | grep -q '^DISTRO_APP_OK version=status=scan$'; then
        got="runs"
        result="runs"
    else
        got="does-not-run"
        result="does-not-run"
    fi
    {
        echo "RESULT image=${image} os=\"${os}\" glibc=\"${glibc}\" glib=\"${glib}\" result=${result} exit=${app_rc:-missing} expected=${expected}"
        if [ "$got" = "runs" ]; then
            printf '%s\n' "$output" | grep -E '^DISTRO_(VERSION|STATUS|SCAN|APP)_OK' | sed 's/^/  /'
        else
            local err
            err="$(printf '%s\n' "$output" | grep -v '^WF_' | tail -n 1)"
            echo "  error: ${err}"
        fi
    } | tee -a "$OUT"
    if [ "$got" != "$expected" ]; then
        echo "FAIL: ${image} expected ${expected} but got ${got}" | tee -a "$OUT" >&2
        failures=$((failures + 1))
    fi
}

for spec in "${EXPECTED_RESULTS[@]}"; do
    IFS='|' read -r image kind expected <<< "$spec"
    report_one "$spec" "$expected"
done
for spec in "${UNSUPPORTED_RESULTS[@]}"; do
    IFS='|' read -r image kind expected <<< "$spec"
    report_one "$spec" "$expected"
done

if [ "$failures" -ne 0 ]; then
    echo "FAIL: ${failures} distribution result(s) did not match expected results; see $OUT" >&2
    exit 1
fi
echo "All expected distribution results matched; results written to $OUT"
