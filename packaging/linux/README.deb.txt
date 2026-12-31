Whyfy @VERSION@ for Linux x64 (Debian package)
===============================================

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

Install, upgrade and remove
---------------------------
Install or upgrade with apt (use ./ or an absolute path for a local .deb):

    sudo apt install ./whyfy_@VERSION@_amd64.deb

Quit Whyfy from its popover or tray menu before upgrading or removing it, then
start the new version again after the upgrade. Running Whyfy after an upgrade
or removal is normal for a desktop app, but quitting first lets the old copy
exit cleanly.

Remove it with:

    sudo apt remove whyfy

The package installs /usr/bin/whyfy, the desktop entry
/usr/share/applications/whyfy.desktop, icons under
/usr/share/icons/hicolor/, the manual page /usr/share/man/man1/whyfy.1.gz,
and documentation under /usr/share/doc/whyfy/.

Start and start at login
------------------------
Start Whyfy from your application menu or run:

    /usr/bin/whyfy

Enable or disable start at login from the popover, or run:

    /usr/bin/whyfy --enable-login
    /usr/bin/whyfy --disable-login

The autostart entry is ~/.config/autostart/whyfy.desktop. It includes TryExec
so desktops skip it while /usr/bin/whyfy is not installed; it works again after
a reinstall. Removing the package does not edit your home folder, so the entry
stays in place while you have start at login enabled.

Command line
------------
  /usr/bin/whyfy --status      show the running app's status
  /usr/bin/whyfy --scan        ask the running app to scan and print networks
  /usr/bin/whyfy --help
  /usr/bin/whyfy --version

Configuration and logs
----------------------
Copy the example to create an optional configuration file:

    mkdir -p ~/.config/whyfy
    cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json

Edit it to set scan_interval, switch_threshold_dbm, cooldown_period, whitelist
or confirm_scans. Logs are written to ~/.local/state/whyfy/logs/whyfy.log.
