#!/usr/bin/env bash
set -euo pipefail

VERSION="0.0.27"
BASE_URL="https://github.com/anomalyco/blood/releases/download/v${VERSION}"

host="$(uname -s)/$(uname -m)"
case "$host" in
  Darwin/arm64)
    ARCHIVE="blood-${VERSION}-macos-arm64.tar.gz"
    EXPECTED_SHA256="cc95dee3f8a31e936fe7514a99278d6b0498cbb72079a117b37cb08515e1ce2a"
    ;;
  Linux/x86_64)
    ARCHIVE="blood-${VERSION}-linux-x86_64.tar.gz"
    EXPECTED_SHA256="cf8ed8424b7a6bf28425c3464ba9f4d4c005bd0a3c424a14df612ece0e28878a"
    ;;
  *)
    echo "Unsupported host for pinned Blood ${VERSION}: ${host}" >&2
    exit 1
    ;;
esac

dest="${BLOOD_INSTALL_DIR:-${RUNNER_TEMP:-/tmp}/blood-${VERSION}}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

curl -fsSL --retry 3 --retry-delay 2 --max-redirs 5 -o "$work/SHA256SUMS.txt" "$BASE_URL/SHA256SUMS.txt"
curl -fsSL --retry 3 --retry-delay 2 --max-redirs 5 -o "$work/$ARCHIVE" "$BASE_URL/$ARCHIVE"

manifest_sha="$(
  awk -v name="$ARCHIVE" '
    $2 == name || $2 == ("*" name) {
      digest = tolower($1)
      if (seen != "" && seen != digest) {
        print "CONFLICT" > "/dev/stderr"
        exit 1
      }
      seen = digest
    }
    END { print seen }
  ' "$work/SHA256SUMS.txt"
)"
if [ "$manifest_sha" != "$EXPECTED_SHA256" ]; then
  echo "Published SHA256SUMS.txt digest for $ARCHIVE does not match the pinned checksum (got '${manifest_sha}')" >&2
  exit 1
fi

if command -v sha256sum >/dev/null 2>&1; then
  actual_sha="$(sha256sum "$work/$ARCHIVE" | awk '{print tolower($1)}')"
else
  actual_sha="$(shasum -a 256 "$work/$ARCHIVE" | awk '{print tolower($1)}')"
fi
if [ "$actual_sha" != "$EXPECTED_SHA256" ]; then
  echo "SHA-256 mismatch for $ARCHIVE: got $actual_sha, expected $EXPECTED_SHA256" >&2
  exit 1
fi

if tar -tzf "$work/$ARCHIVE" | grep -Eq '(^/|^[A-Za-z]:|(^|/)\.\.(/|$))'; then
  echo "Archive $ARCHIVE contains an unsafe path" >&2
  exit 1
fi

rm -rf "$dest"
mkdir -p "$dest"
tar -xzf "$work/$ARCHIVE" -C "$dest"
if [ ! -x "$dest/blood" ]; then
  echo "Archive $ARCHIVE did not unpack an executable blood binary" >&2
  exit 1
fi

version_output="$("$dest/blood" --version | head -n 1)"
case "$version_output" in
  "blood ${VERSION}"|"blood ${VERSION} "*) ;;
  *)
    echo "Unexpected blood version output: $version_output" >&2
    exit 1
    ;;
esac

echo "$dest" >> "$GITHUB_PATH"
echo "Installed $version_output from $ARCHIVE (sha256 $actual_sha)"

# Blood loads libLLVM at runtime. The macOS runner image ships Homebrew llvm@18,
# which is outside Blood's default search paths, so point BLOOD_LIBLLVM at it.
if [ "$(uname -s)" = "Darwin" ] && [ -n "${GITHUB_ENV:-}" ]; then
  llvm_lib=""
  for dir in \
    /opt/homebrew/opt/llvm/lib /usr/local/opt/llvm/lib \
    /opt/homebrew/opt/llvm@23/lib /usr/local/opt/llvm@23/lib \
    /opt/homebrew/opt/llvm@18/lib /usr/local/opt/llvm@18/lib; do
    if [ -f "$dir/libLLVM.dylib" ]; then
      llvm_lib="$dir/libLLVM.dylib"
      break
    fi
    for candidate in "$dir"/libLLVM.[0-9]*.dylib; do
      if [ -f "$candidate" ]; then
        llvm_lib="$candidate"
        break
      fi
    done
    if [ -n "$llvm_lib" ]; then
      break
    fi
  done
  if [ -n "$llvm_lib" ]; then
    echo "BLOOD_LIBLLVM=$llvm_lib" >> "$GITHUB_ENV"
    echo "Using libLLVM $llvm_lib"
  fi
fi
