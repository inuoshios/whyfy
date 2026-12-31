#!/bin/sh
# Install Whyfy for the current user under ~/.local. No root needed.
# Safe to run more than once; it updates the installed files in place.
set -eu

say() { printf '%s\n' "$*"; }
die() { printf 'whyfy-install: %s\n' "$*" >&2; exit 1; }

if [ "$(id -u)" -eq 0 ]; then
    die "refusing to run as root; this installs Whyfy for the current user under ~/.local. Run it as your normal user (no root is needed)."
fi

# Quote a path for the Desktop Entry Exec key: Exec double-quote escaping
# first (\", \\, \`, \$ and %% for literal percent), then Desktop Entry string
# escaping (every backslash doubled).
desktop_exec_quote() {
    EXEC_PATH="$1" awk 'BEGIN {
        s = ENVIRON["EXEC_PATH"];
        out = "\"";
        for (i = 1; i <= length(s); i++) {
            c = substr(s, i, 1);
            if (c == "\\") {
                out = out "\\\\\\\\";
            } else if (c == "\"" || c == "$" || c == "`") {
                out = out "\\\\" c;
            } else if (c == "%") {
                out = out "%%";
            } else {
                out = out c;
            }
        }
        out = out "\"";
        print out;
    }'
}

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

# Check that the bundled binary can run here before installing anything; a
# missing glibc/GLib/GTK/NetworkManager dependency shows up here clearly.
version_out=""
if ! version_out="$("$HERE/bin/whyfy" --version 2>&1)"; then
    printf 'whyfy-install: the bundled whyfy binary cannot run on this system.\n' >&2
    [ -n "$version_out" ] && printf 'whyfy-install: %s\n' "$version_out" >&2
    die "supported systems: Ubuntu 22.04, Debian 12, Ubuntu 24.04, Debian 13 and Fedora (x86-64; glibc 2.35+, GLib 2.72+, GTK 3, NetworkManager)."
fi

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
# have ~/.local/bin on PATH. Generate the entry with Desktop Entry escaping
# rather than substituting with sed, so paths with spaces or shell characters
# stay valid; TryExec stays a plain path so GIO can test it directly.
exec_value="$(desktop_exec_quote "$BIN_DIR/whyfy")"
case "$exec_value" in
    *"
"*) die "the install path must not contain a newline." ;;
esac
tmp_desktop="$APPS_DIR/.whyfy.desktop.$$"
trap 'rm -f "$tmp_desktop"' EXIT HUP INT TERM
while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in
        Exec=*) printf 'Exec=%s\n' "$exec_value" ;;
        TryExec=*) printf 'TryExec=%s\n' "$BIN_DIR/whyfy" ;;
        *) printf '%s\n' "$line" ;;
    esac
done < "$HERE/share/applications/whyfy.desktop" > "$tmp_desktop"
chmod 0644 "$tmp_desktop"
mv -f "$tmp_desktop" "$APPS_DIR/whyfy.desktop"
trap - EXIT HUP INT TERM


say "Installed Whyfy to $BIN_DIR/whyfy"
say "Desktop entry: $APPS_DIR/whyfy.desktop"
case ":${PATH}:" in
    *":$BIN_DIR:"*) ;;
    *) say "Note: $BIN_DIR is not on your PATH. Add it or run $BIN_DIR/whyfy directly." ;;
esac
