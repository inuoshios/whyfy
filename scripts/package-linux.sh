#!/usr/bin/env bash
# Package a Linux x64 release build of Whyfy:
#   whyfy-<version>-linux-x64.tar.gz  (binary, desktop entry, icon, config
#                                      example, readme, license,
#                                      install/uninstall)
#   whyfy_<version>_amd64.deb         (same app files for apt)
# plus a .sha256 file for each, versioned from VERSION.
#
# Usage: scripts/package-linux.sh [path-to-release-binary]
# Default binary: build/whyfy (built with `blood build whyfy.main --release
# --target linux-x64 -o build/whyfy`).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${1:-$ROOT/build/whyfy}"
OUT="${WHYFY_DIST_DIR:-$ROOT/dist/linux}"

say() { printf '%s\n' "$*"; }
die() { printf 'whyfy-package: %s\n' "$*" >&2; exit 1; }

[ "$(uname -s)" = "Linux" ] || die "run this on Linux (it checks and packages a Linux binary)."
[ "$(uname -m)" = "x86_64" ] || die "build Linux x64 packages on an x86_64 host (found $(uname -m))."
[ -f "$BIN" ] && [ -x "$BIN" ] || die "release binary not found or not executable: $BIN"

version="$(tr -d '\r\n' < "$ROOT/VERSION")"
case "$version" in
    '' | *[!0-9.]* | .* | *. | *..*) die "invalid VERSION: '$version'" ;;
esac

expected="whyfy ${version} (Blood)"
actual="$("$BIN" --version)" || die "could not run $BIN --version"
[ "$actual" = "$expected" ] || \
    die "binary version '$actual' does not match VERSION '$version' (expected '$expected')"

for tool in tar gzip sha256sum dpkg-deb install sed awk du find mktemp; do
    command -v "$tool" >/dev/null 2>&1 || die "$tool is required."
done
for file in \
    "$ROOT/LICENSE" \
    "$ROOT/packaging/linux/whyfy.desktop" \
    "$ROOT/packaging/linux/whyfy.svg" \
    "$ROOT/packaging/linux/whyfy.png" \
    "$ROOT/packaging/linux/README.txt" \
    "$ROOT/packaging/linux/README.deb.txt" \
    "$ROOT/packaging/linux/copyright" \
    "$ROOT/packaging/linux/whyfy.1" \
    "$ROOT/packaging/linux/whyfy.deb.1" \
    "$ROOT/packaging/linux/install.sh" \
    "$ROOT/packaging/linux/uninstall.sh" \
    "$ROOT/install/config.example.json"; do
    [ -f "$file" ] || die "missing packaging source: $file"
done

tmp="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-package.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$OUT"
rm -f "$OUT/whyfy-${version}-linux-x64.tar.gz" \
      "$OUT/whyfy-${version}-linux-x64.tar.gz.sha256" \
      "$OUT/whyfy_${version}_amd64.deb" \
      "$OUT/whyfy_${version}_amd64.deb.sha256"

stamp="$(LC_ALL=C date -Ru)"
if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then
    stamp="$(LC_ALL=C date -Ru -d "@${SOURCE_DATE_EPOCH}")"
fi
mtime="${SOURCE_DATE_EPOCH:-0}"

# ---- tarball ---------------------------------------------------------------
tarbase="$tmp/whyfy-${version}-linux-x64"
mkdir -p "$tarbase/bin" \
         "$tarbase/share/applications" \
         "$tarbase/share/icons/hicolor/scalable/apps" \
         "$tarbase/share/icons/hicolor/256x256/apps" \
         "$tarbase/share/man/man1" \
         "$tarbase/share/doc/whyfy"
install -m 0755 "$BIN" "$tarbase/bin/whyfy"
install -m 0644 "$ROOT/packaging/linux/whyfy.desktop" \
    "$tarbase/share/applications/whyfy.desktop"
install -m 0644 "$ROOT/packaging/linux/whyfy.svg" \
    "$tarbase/share/icons/hicolor/scalable/apps/whyfy.svg"
install -m 0644 "$ROOT/packaging/linux/whyfy.png" \
    "$tarbase/share/icons/hicolor/256x256/apps/whyfy.png"
install -m 0644 "$ROOT/packaging/linux/whyfy.1" "$tarbase/share/man/man1/whyfy.1"
install -m 0644 "$ROOT/install/config.example.json" \
    "$tarbase/share/doc/whyfy/config.example.json"
install -m 0644 "$ROOT/LICENSE" "$tarbase/LICENSE"
sed "s/@VERSION@/${version}/g" "$ROOT/packaging/linux/README.txt" > "$tarbase/README.txt"
install -m 0755 "$ROOT/packaging/linux/install.sh" "$tarbase/install.sh"
install -m 0755 "$ROOT/packaging/linux/uninstall.sh" "$tarbase/uninstall.sh"

tarball="$OUT/whyfy-${version}-linux-x64.tar.gz"
(
    cd "$tmp"
    tar --sort=name --owner=0 --group=0 --numeric-owner --mtime="@${mtime}" \
        -cf - "whyfy-${version}-linux-x64" | gzip -9n > "$tarball"
)

# ---- .deb ------------------------------------------------------------------
debroot="$tmp/deb"
mkdir -p "$debroot/DEBIAN" \
         "$debroot/usr/bin" \
         "$debroot/usr/share/applications" \
         "$debroot/usr/share/icons/hicolor/scalable/apps" \
         "$debroot/usr/share/icons/hicolor/256x256/apps" \
         "$debroot/usr/share/man/man1" \
         "$debroot/usr/share/doc/whyfy"
install -m 0755 "$BIN" "$debroot/usr/bin/whyfy"
install -m 0644 "$ROOT/packaging/linux/whyfy.desktop" \
    "$debroot/usr/share/applications/whyfy.desktop"
install -m 0644 "$ROOT/packaging/linux/whyfy.svg" \
    "$debroot/usr/share/icons/hicolor/scalable/apps/whyfy.svg"
install -m 0644 "$ROOT/packaging/linux/whyfy.png" \
    "$debroot/usr/share/icons/hicolor/256x256/apps/whyfy.png"
gzip -9n -c "$ROOT/packaging/linux/whyfy.deb.1" > "$debroot/usr/share/man/man1/whyfy.1.gz"
chmod 0644 "$debroot/usr/share/man/man1/whyfy.1.gz"
sed "s/@VERSION@/${version}/g" "$ROOT/packaging/linux/README.deb.txt" > \
    "$debroot/usr/share/doc/whyfy/README.txt"
install -m 0644 "$ROOT/packaging/linux/copyright" \
    "$debroot/usr/share/doc/whyfy/copyright"
install -m 0644 "$ROOT/install/config.example.json" \
    "$debroot/usr/share/doc/whyfy/config.example.json"
cat > "$tmp/changelog" <<CHANGELOG
whyfy (${version}) unstable; urgency=medium

  * Release ${version}.

 -- Whyfy <noreply@whyfy.invalid>  ${stamp}
CHANGELOG
gzip -9n -c "$tmp/changelog" > "$debroot/usr/share/doc/whyfy/changelog.gz"
chmod 0644 "$debroot/usr/share/doc/whyfy/changelog.gz"

installed_kb="$(du -sk "$debroot/usr" | awk '{print $1}')"
cat > "$debroot/DEBIAN/control" <<CONTROL
Package: whyfy
Version: ${version}
Section: net
Priority: optional
Architecture: amd64
Maintainer: Whyfy <noreply@whyfy.invalid>
Installed-Size: ${installed_kb}
Depends: libc6 (>= 2.35), libgdk-3-0t64 | libgdk-3-0 | libgtk-3-0t64 (>= 3.24.33) | libgtk-3-0 (>= 3.24.33), libglib2.0-0t64 (>= 2.72) | libglib2.0-0 (>= 2.72), libatk1.0-0t64 | libatk1.0-0, libpango-1.0-0, libpangocairo-1.0-0, libcairo2, libsystemd0 (>= 240), network-manager
Homepage: https://github.com/inuoshios/whyfy
Description: Wi-Fi switcher that moves to stronger saved networks
 Whyfy lives in the system tray, watches the current Wi-Fi connection,
 switches to a stronger saved network when reception gets weak, and
 reconnects when the connection drops.
CONTROL
chmod 0644 "$debroot/DEBIAN/control"

deb="$OUT/whyfy_${version}_amd64.deb"
dpkg-deb --root-owner-group --build "$debroot" "$deb" >/dev/null

# ---- checksums -------------------------------------------------------------
(
    cd "$OUT"
    sha256sum "$(basename "$tarball")" > "$(basename "$tarball").sha256"
    sha256sum "$(basename "$deb")" > "$(basename "$deb").sha256"
)

say "Built Linux packages for Whyfy ${version}:"
say "  $tarball"
say "  ${tarball}.sha256"
say "  $deb"
say "  ${deb}.sha256"
