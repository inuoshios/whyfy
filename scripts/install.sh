#!/bin/sh
# Install Whyfy from the latest GitHub release on macOS arm64.
#
#   curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
#
# Env overrides:
#   WHYFY_VERSION=1.1.1   install a specific release (default: latest)
#   WHYFY_APP_DIR=DIR     install DIR/Whyfy.app (default: /Applications if writable, else ~/Applications)
#   WHYFY_CLI_DIR=DIR     place the whyfy command here (default: /usr/local/bin if writable, else ~/.local/bin)
#   WHYFY_NO_OPEN=1       do not launch Whyfy after installing
set -eu

REPO="${WHYFY_REPO:-inuoshios/whyfy}"

say() { printf '%s\n' "$*"; }
die() { printf 'whyfy-install: %s\n' "$*" >&2; exit 1; }

[ "$(uname -s)" = "Darwin" ] || die "Whyfy requires macOS."
[ "$(uname -m)" = "arm64" ] || die "Whyfy requires an Apple Silicon Mac (found $(uname -m))."
macos_major="$(sw_vers -productVersion | cut -d. -f1)"
[ "$macos_major" -ge 15 ] 2>/dev/null || die "Whyfy requires macOS 15 or newer."
for tool in curl ditto shasum xattr; do
    command -v "$tool" >/dev/null 2>&1 || die "$tool is required."
done

version="${WHYFY_VERSION:-}"
if [ -z "$version" ]; then
    latest="$(curl -fsSLI -o /dev/null -w '%{url_effective}' "https://github.com/${REPO}/releases/latest")" ||
        die "could not find the latest Whyfy release."
    version="${latest##*/v}"
fi
case "$version" in
    '' | *[!0-9.]* | .* | *. | *..*) die "could not determine a valid release version (got '$version'); set WHYFY_VERSION." ;;
esac

asset="Whyfy-${version}-macos-arm64.zip"
base="https://github.com/${REPO}/releases/download/v${version}"

tmp="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-install.XXXXXX")"
cleanup() { rm -rf "$tmp"; }
trap cleanup EXIT INT TERM

say "Downloading Whyfy ${version}..."
curl -fsSL "$base/$asset" -o "$tmp/$asset" || die "download failed: $base/$asset"
curl -fsSL "$base/$asset.sha256" -o "$tmp/$asset.sha256" || die "could not download the checksum for $asset."
(cd "$tmp" && shasum -a 256 -c "$asset.sha256") >/dev/null || die "checksum verification failed for $asset."
ditto -x -k "$tmp/$asset" "$tmp/unpacked" || die "could not unpack $asset."
[ -d "$tmp/unpacked/Whyfy.app" ] || die "the archive did not contain Whyfy.app."

app_dir="${WHYFY_APP_DIR:-}"
if [ -z "$app_dir" ]; then
    if [ -w /Applications ]; then
        app_dir="/Applications"
    else
        app_dir="${HOME}/Applications"
    fi
fi
mkdir -p "$app_dir" || die "could not create $app_dir."
dest="$app_dir/Whyfy.app"

if [ -d "$dest" ]; then
    if pgrep -f "$dest/Contents/MacOS/whyfy" >/dev/null 2>&1; then
        say "Stopping the running Whyfy at $dest..."
        pkill -f "$dest/Contents/MacOS/whyfy" 2>/dev/null || true
        sleep 1
    fi
    rm -rf "$dest" || die "could not replace $dest."
fi
ditto "$tmp/unpacked/Whyfy.app" "$dest" || die "could not copy Whyfy.app to $dest."
# Release builds use a local certificate, not Apple notarization; clear the quarantine flag.
xattr -dr com.apple.quarantine "$dest" 2>/dev/null || true

cli_dir="${WHYFY_CLI_DIR:-}"
if [ -z "$cli_dir" ]; then
    if [ -d /usr/local/bin ] && [ -w /usr/local/bin ]; then
        cli_dir="/usr/local/bin"
    else
        cli_dir="${HOME}/.local/bin"
    fi
fi
mkdir -p "$cli_dir" || die "could not create $cli_dir."
ln -sf "$dest/Contents/MacOS/whyfy" "$cli_dir/whyfy" || die "could not link whyfy into $cli_dir."

say "Installed Whyfy ${version} to ${dest}"
say "Command line: ${cli_dir}/whyfy"
case ":${PATH}:" in
    *":${cli_dir}:"*) ;;
    *) say "Note: ${cli_dir} is not on your PATH. Add it or run ${cli_dir}/whyfy directly." ;;
esac

if [ "${WHYFY_NO_OPEN:-0}" = "1" ]; then
    say "Open ${dest} from Finder, approve Location access when macOS asks, then toggle Start at login in the popover."
else
    say "Opening Whyfy. Approve Location access when macOS asks, then toggle Start at login in the popover."
    open "$dest" || say "Could not open Whyfy automatically. Open ${dest} from Finder."
fi
