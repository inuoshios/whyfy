#!/usr/bin/env bash
# Build the Linux x64 release binary in a clean Ubuntu 22.04 container.
#
# Ubuntu 22.04 ships Clang 14, which Blood 0.0.27 rejects (it needs Clang 16+
# opaque pointers), so the container installs Clang 18 from LLVM's official
# apt.llvm.org jammy repository. The pinned Blood 0.0.27 archive is downloaded
# and checksum-verified inside the container. Building on 22.04 avoids newer
# glibc packed relocations (GLIBC_ABI_DT_RELR) and newer GLib header macros
# (g_string_free_and_steal), so one binary runs on Ubuntu 22.04 and Debian 12
# as well as newer distributions.
#
# Usage: scripts/build-linux-release.sh [output-path]
# Default output: build/whyfy
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/build/whyfy}"

say() { printf '%s\n' "$*"; }
die() { printf 'whyfy-build: %s\n' "$*" >&2; exit 1; }

command -v docker >/dev/null 2>&1 || die "docker is required to build in the Ubuntu 22.04 container."
[ -f "$ROOT/VERSION" ] || die "missing $ROOT/VERSION"

mkdir -p "$(dirname "$OUT")"
OUT_DIR="$(cd "$(dirname "$OUT")" && pwd)"
OUT_NAME="$(basename "$OUT")"

version="$(tr -d '\r\n' < "$ROOT/VERSION")"
case "$version" in
    '' | *[!0-9.]* | .* | *. | *..*) die "invalid VERSION: '$version'" ;;
esac

docker run --rm --platform linux/amd64 \
    -v "$ROOT":/src:ro \
    -v "$OUT_DIR":/out \
    -w /src \
    -e "WHYFY_VERSION=${version}" \
    -e "OUT_NAME=${OUT_NAME}" \
    ubuntu:22.04 bash -lc '
        set -euo pipefail
        export DEBIAN_FRONTEND=noninteractive
        apt-get update -qq > /tmp/apt.log 2>&1
        apt-get install -y -qq --no-install-recommends \
            ca-certificates curl gnupg tar gzip binutils \
            libgtk-3-dev libsystemd-dev >> /tmp/apt.log 2>&1 || {
            tail -80 /tmp/apt.log >&2
            exit 1
        }
        LLVM_KEY_FINGERPRINT="6084F3CF814B57C1CF12EFD515CF4D18AF4F7421"
        curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key -o /tmp/llvm-snapshot.gpg.key
        actual_fpr="$(gpg --show-keys --with-colons /tmp/llvm-snapshot.gpg.key 2>/dev/null |
            awk -F: "\$1 == \"fpr\" {print \$10; exit}")"
        if [ "$actual_fpr" != "$LLVM_KEY_FINGERPRINT" ]; then
            echo "apt.llvm.org key fingerprint mismatch: got ${actual_fpr}, expected ${LLVM_KEY_FINGERPRINT}" >&2
            exit 1
        fi
        gpg --dearmor -o /usr/share/keyrings/llvm.gpg < /tmp/llvm-snapshot.gpg.key
        echo "deb [signed-by=/usr/share/keyrings/llvm.gpg] https://apt.llvm.org/jammy/ llvm-toolchain-jammy-18 main" \
            > /etc/apt/sources.list.d/llvm.list
        apt-get update -qq >> /tmp/apt.log 2>&1
        apt-get install -y -qq --no-install-recommends clang-18 lld-18 >> /tmp/apt.log 2>&1 || {
            tail -80 /tmp/apt.log >&2
            exit 1
        }
        clang-18 --version | head -n 1

        BLOOD_VERSION="0.0.27"
        BLOOD_ARCHIVE="blood-${BLOOD_VERSION}-linux-x86_64.tar.gz"
        BLOOD_SHA256="cf8ed8424b7a6bf28425c3464ba9f4d4c005bd0a3c424a14df612ece0e28878a"
        mkdir -p /opt/blood
        curl -fsSL --retry 3 --retry-delay 2 \
            -o "/tmp/${BLOOD_ARCHIVE}" \
            "https://github.com/anomalyco/blood/releases/download/v${BLOOD_VERSION}/${BLOOD_ARCHIVE}"
        echo "${BLOOD_SHA256}  /tmp/${BLOOD_ARCHIVE}" | sha256sum -c -
        tar -xzf "/tmp/${BLOOD_ARCHIVE}" -C /opt/blood
        [ -x /opt/blood/blood ] || { echo "Blood archive did not contain blood" >&2; exit 1; }
        /opt/blood/blood --version | head -n 1

        BLOOD_CC=/usr/bin/clang-18 /opt/blood/blood build whyfy.main --release \
            --target linux-x64 -o "/out/${OUT_NAME}"
        actual="$(/out/${OUT_NAME} --version)"
        expected="whyfy ${WHYFY_VERSION} (Blood)"
        [ "$actual" = "$expected" ] || {
            echo "built binary version mismatch: got \"$actual\", expected \"$expected\"" >&2
            exit 1
        }
        if readelf -V "/out/${OUT_NAME}" | grep -Eq "GLIBC_ABI_DT_RELR|GLIBC_2\.(3[5-9]|[4-9][0-9])"; then
            echo "built binary requires a newer glibc than Ubuntu 22.04" >&2
            exit 1
        fi
        if nm -D "/out/${OUT_NAME}" | grep -q g_string_free_and_steal; then
            echo "built binary references g_string_free_and_steal (needs newer GLib)" >&2
            exit 1
        fi
        echo "built Linux x64 release binary with pinned Blood ${BLOOD_VERSION}: ${actual}"
    '

[ -f "$OUT" ] || die "container did not produce $OUT"
[ -x "$OUT" ] || die "container output is not executable: $OUT"
say "Built Linux x64 release binary: $OUT"
