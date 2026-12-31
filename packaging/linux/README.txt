Whyfy @VERSION@ for Linux x64
==============================

Whyfy is a Wi-Fi switcher that lives in the system tray, watches your current
connection, switches to a stronger saved network when reception gets weak, and
reconnects when the connection drops. On Linux it uses NetworkManager.

Requirements
------------
- x86-64 Linux with glibc 2.35 or newer and GLib 2.72 or newer
- GTK 3 (3.24.33 or newer), GIO, Cairo/Pango, libsystemd
- NetworkManager managing the Wi-Fi adapter
- Built on Ubuntu 22.04. Started and checked in containers of Ubuntu 22.04,
  Ubuntu 24.04, Debian 12, Debian 13 and Fedora 45, with simulated Wi-Fi.
  Not tested on real Wi-Fi hardware or in a real desktop session.

Install from the tarball (current user, no root)
------------------------------------------------
Extract the archive and run:

    ./install.sh

It installs under ~/.local:
  ~/.local/bin/whyfy
  ~/.local/share/applications/whyfy.desktop
  ~/.local/share/icons/hicolor/scalable/apps/whyfy.svg
  ~/.local/share/icons/hicolor/256x256/apps/whyfy.png
  ~/.local/share/whyfy/config.example.json
  ~/.local/share/man/man1/whyfy.1

Run install.sh again to upgrade in place. Quit Whyfy from its popover or tray
menu before upgrading, then start the new copy afterwards. Quit it before
running ./uninstall.sh too. If you do not quit first, the upgrade or uninstall
still works, but the old process keeps running until you quit it.
Run ./uninstall.sh to remove those files, the autostart entry
(~/.config/autostart/whyfy.desktop), and nothing else. It is safe to run twice.
Your configuration in ~/.config/whyfy and your status and logs in
~/.local/state/whyfy are kept as user data.

Install from the .deb (Ubuntu 22.04 and 24.04, Debian 12 and 13, system-wide)
-----------------------------------------------------------------------------
    sudo apt install ./whyfy_@VERSION@_amd64.deb

Uninstall with:

    sudo apt remove whyfy

Start and start at login
------------------------
Start Whyfy from your application menu, or run:

    ~/.local/bin/whyfy

Enable or disable start at login from the popover, or run:

    whyfy --enable-login
    whyfy --disable-login

Command line
------------
  whyfy --status      show the running app's status
  whyfy --scan        ask the running app to scan and print nearby networks
  whyfy --help
  whyfy --version

Configuration and logs
----------------------
Copy the example to create an optional configuration file:

    mkdir -p ~/.config/whyfy
    cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json

Edit it to set scan_interval, switch_threshold_dbm, cooldown_period, whitelist
or confirm_scans. Logs are written to ~/.local/state/whyfy/logs/whyfy.log.
