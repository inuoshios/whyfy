Whyfy @VERSION@ for Windows (x64)
=================================

Whyfy is a Wi-Fi switcher that lives in the notification area (system tray).
It watches your saved networks and switches to a stronger saved network when
one is clearly better, and reconnects when the connection drops.

Requirements
------------
Windows 10 or Windows 11, 64-bit (x64). No installer or extra runtime is
needed: unzip and run whyfy.exe. If the zip includes DLL files, keep them in
the same folder as whyfy.exe.

Using it
--------
1. Run whyfy.exe. A tray icon appears; click it to open the popover.
2. Use the popover to toggle Auto switch, scan now, reconnect, turn Start at
   login on or off, open the log file, or quit.
3. From a terminal you can run:
     whyfy --status    show the running app's status
     whyfy --scan      ask the running app to scan nearby networks
     whyfy --help      show usage
     whyfy --version   show the version

Configuration and logs
----------------------
Copy config.example.json to %APPDATA%\Whyfy\config.json and edit it to change
the scan interval, threshold, cooldown, whitelist or confirmations. Logs and
state are kept in %LOCALAPPDATA%\Whyfy (the log is Logs\whyfy.log).

On Windows 11 24H2 and later, reading Wi-Fi names may require allowing Location
access for Whyfy; the popover has a button that opens the right Settings page.
