#!/bin/bash
# Build the release artifacts for macOS arm64:
#   dist/Whyfy-<version>-macos-arm64.zip   (+ .sha256)
#   dist/Whyfy-<version>-macos-arm64.dmg   (+ .sha256)
#   dist/whyfy.rb                           (Homebrew cask for this build)
#
# Env:
#   SIGN_ID         codesigning identity (default "Whyfy Local Dev")
#   SIGN_FLAGS      codesign flags (default "--timestamp=none"; use
#                   "--timestamp --options runtime" for a Developer ID build)
#   NOTARIZE=1      submit the DMG with xcrun notarytool and staple it
#   NOTARY_PROFILE  keychain profile for notarytool (create with
#                   `xcrun notarytool store-credentials <profile> --apple-id ...`)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

VERSION="$(tr -d '[:space:]' < VERSION)"
[ -n "$VERSION" ] || { echo "package-macos: VERSION is empty" >&2; exit 1; }
SIGN_ID="${SIGN_ID:-Whyfy Local Dev}"
SIGN_FLAGS="${SIGN_FLAGS:---timestamp=none}"

APP="$ROOT/build/Whyfy.app"
PLIST_VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' install/app/Info.plist)"
[ "$PLIST_VERSION" = "$VERSION" ] || {
  echo "package-macos: Info.plist version $PLIST_VERSION does not match VERSION $VERSION" >&2
  exit 1
}

make app SIGN_ID="$SIGN_ID" SIGN_FLAGS="$SIGN_FLAGS"

OUT="$ROOT/dist"
mkdir -p "$OUT"
ZIP="Whyfy-${VERSION}-macos-arm64.zip"
DMG="Whyfy-${VERSION}-macos-arm64.dmg"
rm -f "$OUT/$ZIP" "$OUT/$ZIP.sha256" "$OUT/$DMG" "$OUT/$DMG.sha256" "$OUT/whyfy.rb"

/usr/bin/ditto -c -k --sequesterRsrc --keepParent "$APP" "$OUT/$ZIP"
(cd "$OUT" && shasum -a 256 "$ZIP" > "$ZIP.sha256")

STAGE="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-dmg.XXXXXX")"
cleanup() { rm -rf "$STAGE"; }
trap cleanup EXIT INT TERM
/usr/bin/ditto "$APP" "$STAGE/Whyfy.app"
ln -s /Applications "$STAGE/Applications"
hdiutil create -fs APFS -format ULFO -volname Whyfy -srcfolder "$STAGE" "$OUT/$DMG" >/dev/null
codesign --force --sign "$SIGN_ID" $SIGN_FLAGS "$OUT/$DMG" >/dev/null 2>&1 || true

if [ "${NOTARIZE:-0}" = "1" ]; then
  : "${NOTARY_PROFILE:?Set NOTARY_PROFILE for notarization}"
  xcrun notarytool submit "$OUT/$DMG" --keychain-profile "$NOTARY_PROFILE" --wait
  xcrun stapler staple "$OUT/$DMG"
  xcrun stapler validate "$OUT/$DMG"
else
  echo "package-macos: not notarized (set NOTARIZE=1 and NOTARY_PROFILE to notarize)" >&2
fi

(cd "$OUT" && shasum -a 256 "$DMG" > "$DMG.sha256")
SHA256="$(shasum -a 256 "$OUT/$DMG" | awk '{print $1}')"
sed -e "s/@VERSION@/$VERSION/" -e "s/@SHA256@/$SHA256/" packaging/homebrew/whyfy.rb > "$OUT/whyfy.rb"

echo "Built:"
echo "  $OUT/$DMG"
echo "  $OUT/$ZIP"
echo "  $OUT/whyfy.rb"
