#!/bin/sh
# Remove the current user's Whyfy installation under ~/.local.
# Safe to run more than once. Keeps user data: config in ~/.config/whyfy and
# status/logs in ~/.local/state/whyfy.
set -eu

say() { printf '%s\n' "$*"; }
die() { printf 'whyfy-uninstall: %s\n' "$*" >&2; exit 1; }

if [ "$(id -u)" -eq 0 ]; then
    die "refusing to run as root; this removes the current user's Whyfy files under ~/.local. Run it as your normal user (no root is needed)."
fi

[ -n "${HOME:-}" ] || die "HOME is not set."
case "$HOME" in
    /*) ;;
    *) die "HOME must be an absolute path (got '$HOME')." ;;
esac

BIN_DIR="$HOME/.local/bin"
DATA_DIR="${XDG_DATA_HOME:-$HOME/.local/share}"
CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}"
STATE_DIR="${XDG_STATE_HOME:-$HOME/.local/state}"
case "$DATA_DIR" in
    /*) ;;
    *) die "XDG_DATA_HOME must be an absolute path (got '$DATA_DIR')." ;;
esac
case "$CONFIG_DIR" in
    /*) ;;
    *) die "XDG_CONFIG_HOME must be an absolute path (got '$CONFIG_DIR')." ;;
esac

rm -f "$BIN_DIR/whyfy"
rm -f "$DATA_DIR/applications/whyfy.desktop"
rm -f "$DATA_DIR/icons/hicolor/scalable/apps/whyfy.svg"
rm -f "$DATA_DIR/icons/hicolor/256x256/apps/whyfy.png"
rm -f "$DATA_DIR/man/man1/whyfy.1"
rm -f "$DATA_DIR/whyfy/config.example.json"
rm -f "$CONFIG_DIR/autostart/whyfy.desktop"

# Remove only directories left empty; never touch other apps' files.
rmdir "$DATA_DIR/whyfy" 2>/dev/null || true
rmdir "$DATA_DIR/icons/hicolor/scalable/apps" 2>/dev/null || true
rmdir "$DATA_DIR/icons/hicolor/scalable" 2>/dev/null || true
rmdir "$DATA_DIR/icons/hicolor/256x256/apps" 2>/dev/null || true
rmdir "$DATA_DIR/icons/hicolor/256x256" 2>/dev/null || true
rmdir "$DATA_DIR/icons/hicolor" 2>/dev/null || true
rmdir "$DATA_DIR/man/man1" 2>/dev/null || true
rmdir "$DATA_DIR/man" 2>/dev/null || true
rmdir "$DATA_DIR/applications" 2>/dev/null || true
rmdir "$BIN_DIR" 2>/dev/null || true
rmdir "$CONFIG_DIR/autostart" 2>/dev/null || true


say "Removed Whyfy. Kept user data in $CONFIG_DIR/whyfy and $STATE_DIR/whyfy."
