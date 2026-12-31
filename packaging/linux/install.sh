#!/bin/sh
# Install Whyfy for the current user under ~/.local. No root needed.
# Safe to run more than once; it updates the installed files in place.
set -eu

say() { printf '%s\n' "$*"; }
die() { printf 'whyfy-install: %s\n' "$*" >&2; exit 1; }

HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
[ -x "$HERE/bin/whyfy" ] || die "bin/whyfy is missing; run install.sh from the extracted archive."
[ -f "$HERE/share/applications/whyfy.desktop" ] || die "whyfy.desktop is missing from the archive."
[ -n "${HOME:-}" ] || die "HOME is not set."
case "$HOME" in
    /*) ;;
    *) die "HOME must be an absolute path (got '$HOME')." ;;
esac

BIN_DIR="$HOME/.local/bin"
DATA_DIR="${XDG_DATA_HOME:-$HOME/.local/share}"
case "$DATA_DIR" in
    /*) ;;
    *) die "XDG_DATA_HOME must be an absolute path (got '$DATA_DIR')." ;;
esac

APPS_DIR="$DATA_DIR/applications"
ICON_SCALABLE="$DATA_DIR/icons/hicolor/scalable/apps"
ICON_PNG="$DATA_DIR/icons/hicolor/256x256/apps"
MAN_DIR="$DATA_DIR/man/man1"
SHARE_DIR="$DATA_DIR/whyfy"

mkdir -p "$BIN_DIR" "$APPS_DIR" "$ICON_SCALABLE" "$ICON_PNG" "$MAN_DIR" "$SHARE_DIR"
install -m 0755 "$HERE/bin/whyfy" "$BIN_DIR/whyfy"
install -m 0644 "$HERE/share/icons/hicolor/scalable/apps/whyfy.svg" "$ICON_SCALABLE/whyfy.svg"
install -m 0644 "$HERE/share/icons/hicolor/256x256/apps/whyfy.png" "$ICON_PNG/whyfy.png"
install -m 0644 "$HERE/share/man/man1/whyfy.1" "$MAN_DIR/whyfy.1"
install -m 0644 "$HERE/share/doc/whyfy/config.example.json" "$SHARE_DIR/config.example.json"

# Point the desktop entry at the user-local binary; GUI launchers often do not
# have ~/.local/bin on PATH.
tmp_desktop="$APPS_DIR/.whyfy.desktop.$$"
trap 'rm -f "$tmp_desktop"' EXIT HUP INT TERM
sed -e "s|^Exec=whyfy\$|Exec=$BIN_DIR/whyfy|" \
    -e "s|^TryExec=whyfy\$|TryExec=$BIN_DIR/whyfy|" \
    "$HERE/share/applications/whyfy.desktop" > "$tmp_desktop"
chmod 0644 "$tmp_desktop"
mv -f "$tmp_desktop" "$APPS_DIR/whyfy.desktop"
trap - EXIT HUP INT TERM

command -v update-desktop-database >/dev/null 2>&1 && \
    update-desktop-database "$APPS_DIR" >/dev/null 2>&1 || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && \
    gtk-update-icon-cache -q -t -f "$DATA_DIR/icons/hicolor" >/dev/null 2>&1 || true

say "Installed Whyfy to $BIN_DIR/whyfy"
say "Desktop entry: $APPS_DIR/whyfy.desktop"
case ":${PATH}:" in
    *":$BIN_DIR:"*) ;;
    *) say "Note: $BIN_DIR is not on your PATH. Add it or run $BIN_DIR/whyfy directly." ;;
esac
