#!/usr/bin/env bash
# Run the Linux x64 release binary in clean Debian 12, Ubuntu 22.04 and Fedora
# containers with only the runtime libraries installed, and report the result
# as it is. This prints one RESULT line per container; a container that loads
# the binary but exits with an error is a reported result, not a script error.
# Usage: native/linux/tests/test_distro_binary.sh [path-to-binary] [out-file]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
BIN_ARG="${1:-$ROOT/build/whyfy}"
BIN="$(cd "$(dirname "$BIN_ARG")" && pwd)/$(basename "$BIN_ARG")"
OUT="${2:-$ROOT/build/linux-distro-results.txt}"
[ -x "$BIN" ] || { echo "binary not found or not executable: $BIN" >&2; exit 1; }
command -v docker >/dev/null 2>&1 || { echo "docker is required" >&2; exit 1; }

mkdir -p "$(dirname "$OUT")"
: > "$OUT"

run_deb() {
    local image=$1
    docker run --rm --platform linux/amd64 -v "$BIN":/whyfy:ro "$image" bash -lc '
        set -euo pipefail
        export DEBIAN_FRONTEND=noninteractive
        apt-get update -qq > /tmp/whyfy-apt.log 2>&1
        apt-get install -y -qq --no-install-recommends libgtk-3-0 libglib2.0-0 libsystemd0 >> /tmp/whyfy-apt.log 2>&1 || {
            cat /tmp/whyfy-apt.log >&2
            exit 1
        }
        . /etc/os-release
        echo "WF_OS=${PRETTY_NAME}"
        echo "WF_GLIBC=$(ldd --version | head -n 1)"
        echo "WF_GLIB=$(dpkg-query -W -f="\${Version}" libglib2.0-0)"
        set +e
        out="$(/whyfy --version 2>&1)"
        rc=$?
        set -e
        printf "WF_RC=%s\n" "$rc"
        printf "WF_OUT=%s\n" "$out"
        exit 0
    '
}

run_fedora() {
    local image=$1
    docker run --rm --platform linux/amd64 -v "$BIN":/whyfy:ro "$image" bash -lc '
        set -euo pipefail
        dnf install -y -q --setopt=install_weak_deps=False gtk3 glib2 systemd-libs > /tmp/whyfy-dnf.log 2>&1 || {
            tail -60 /tmp/whyfy-dnf.log >&2
            exit 1
        }
        . /etc/os-release
        echo "WF_OS=${PRETTY_NAME}"
        echo "WF_GLIBC=$(ldd --version | head -n 1)"
        echo "WF_GLIB=$(rpm -q --qf "%{VERSION}-%{RELEASE}" glib2)"
        set +e
        out="$(/whyfy --version 2>&1)"
        rc=$?
        set -e
        printf "WF_RC=%s\n" "$rc"
        printf "WF_OUT=%s\n" "$out"
        exit 0
    '
}

report() {
    local image=$1 kind=$2 output rc
    set +e
    if [ "$kind" = deb ]; then
        output="$(run_deb "$image" 2>&1)"
    else
        output="$(run_fedora "$image" 2>&1)"
    fi
    rc=$?
    set -e
    if [ "$rc" -ne 0 ]; then
        printf '%s\n' "$output" >&2
        echo "FAIL: could not run binary in $image (setup failed)" >&2
        return 1
    fi
    local os glibc glib bin_rc bin_out result
    os="$(printf '%s\n' "$output" | sed -n 's/^WF_OS=//p' | head -n 1)"
    glibc="$(printf '%s\n' "$output" | sed -n 's/^WF_GLIBC=//p' | head -n 1)"
    glib="$(printf '%s\n' "$output" | sed -n 's/^WF_GLIB=//p' | head -n 1)"
    bin_rc="$(printf '%s\n' "$output" | sed -n 's/^WF_RC=//p' | head -n 1)"
    bin_out="$(printf '%s\n' "$output" | sed -n 's/^WF_OUT=//p' | head -n 1)"
    if [ "$bin_rc" = "0" ]; then result="runs"; else result="does-not-run"; fi
    {
        echo "RESULT image=${image} os=\"${os}\" glibc=\"${glibc}\" glib=\"${glib}\" result=${result} exit=${bin_rc}"
        if [ "$result" != "runs" ]; then
            echo "  error: ${bin_out}"
        else
            echo "  output: ${bin_out}"
        fi
    } | tee -a "$OUT"
}

report debian:12 deb
report ubuntu:22.04 deb
report fedora:latest dnf
echo "Distribution results written to $OUT"
