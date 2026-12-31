#!/usr/bin/env python3
"""Parse a .desktop file with GIO and verify its Exec and TryExec values."""
import sys

import gi
gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--missing":
        desktop = sys.argv[2]
        try:
            info = Gio.DesktopAppInfo.new_from_filename(desktop)
        except TypeError:
            info = None
        if info is not None:
            raise SystemExit("GIO accepted desktop entry with missing TryExec")
        print("GIO skips desktop entry with missing TryExec", flush=True)
        return 0
    if len(sys.argv) != 4:
        raise SystemExit(
            "usage: check_desktop_entry.py <desktop-file> <exec-path> <tryexec-path>\n"
            "       check_desktop_entry.py --missing <desktop-file>"
        )
    desktop, want_exec, want_try = sys.argv[1:4]
    info = Gio.DesktopAppInfo.new_from_filename(desktop)
    if info is None:
        raise SystemExit("GIO could not parse %s" % desktop)
    cmdline = info.get_commandline()
    ok, argv = GLib.shell_parse_argv(cmdline or "")
    if not ok or not argv or argv[0] != want_exec:
        raise SystemExit(
            "GIO command line %r parses to %r, expected %r" % (cmdline, argv, want_exec)
        )
    tryexec = info.get_string("TryExec")
    if tryexec != want_try:
        raise SystemExit("GIO TryExec is %r, expected plain path %r" % (tryexec, want_try))
    print("GIO desktop entry ok: Exec=%r TryExec=%r" % (cmdline, tryexec), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
