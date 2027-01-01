Whyfy @VERSION@ for Windows (x64)
=================================

Whyfy is a Wi-Fi switcher that lives in the notification area (system tray).
It watches your saved networks and switches to a stronger saved network when
one is clearly better, and reconnects when the connection drops.

Before you run it: Microsoft Visual C++ Redistributable (x64)
-------------------------------------------------------------
Whyfy needs the free Microsoft Visual C++ Redistributable (x64). It is not
included in this zip. Many Windows PCs already have it because other
programs use it. If it is missing, Windows shows an error saying
"VCRUNTIME140.dll was not found" (for example, "The code execution cannot
proceed because VCRUNTIME140.dll was not found") and whyfy.exe does not
start.

Download and install it using Microsoft's official x64 link:
  https://aka.ms/vc14/vc_redist.x64.exe

That is Microsoft's permanent link to the latest supported x64 Visual C++
Redistributable (v14, for Visual Studio 2017-2026), which covers the runtime
Whyfy is built with. After installing it, run whyfy.exe again.

Windows support is experimental
-------------------------------
The Windows version is experimental. It has been tested on Windows build
machines with no Wi-Fi adapter, and the scan, join and automatic switching
logic was tested with a simulated Wi-Fi adapter. It has NOT been tested on
real Wi-Fi hardware yet. Real scans, joining a network and automatic switching
on actual Wi-Fi adapters may not work correctly on every machine. Please keep
that in mind before relying on it.

Before you run it: this app is unsigned
----------------------------------------
The Windows build is not code-signed. When you start whyfy.exe, Microsoft
Defender SmartScreen may show a blue box saying "Windows protected your PC"
or "Microsoft Defender SmartScreen prevented an unrecognized app from
starting". That is expected for an unsigned app. To continue, click the
"More info" link in that box, then click "Run anyway". Your browser may also
warn that the file is not commonly downloaded; keep the file only if you
downloaded it from this project's GitHub Releases.

Check the download first
------------------------
The download comes with a file ending in .sha256. Check it before running
whyfy.exe:
1. Put the .zip and the .sha256 file in the same folder.
2. Open PowerShell in that folder and run:
     Get-FileHash .\whyfy-@VERSION@-windows-x64.zip -Algorithm SHA256
   (In Command Prompt, run:
     certutil -hashfile whyfy-@VERSION@-windows-x64.zip SHA256 )
3. The long string of letters and numbers must match the first part of the
   .sha256 file, ignoring upper/lower case and spaces. If it does not match,
   delete the download and get it again.
4. Only then unzip the whole folder and run whyfy.exe.

Using Whyfy
-----------
Run whyfy.exe. A tray icon appears in the notification area (you may need to
click the small arrow near the clock to see it). Click the icon to open the
popover. From there you can turn Auto switch on or off, scan now, reconnect,
turn Start at login on or off, open the log file, or quit. Whyfy never turns
Wi-Fi on or off.

On Windows 11 24H2 and later, Windows may ask you to allow Location access
before Whyfy can read Wi-Fi network names. If the popover shows a Location
button, click it and allow Location access for Whyfy.

From a terminal in the folder with whyfy.exe, run the commands below.
In Command Prompt:
  whyfy --status    show the running app's status
  whyfy --scan      ask the running app to scan nearby networks
  whyfy --help      show usage
  whyfy --version   show the version

In PowerShell, programs in the current folder need .\ in front:
  .\whyfy.exe --status    show the running app's status
  .\whyfy.exe --scan      ask the running app to scan nearby networks
  .\whyfy.exe --help      show usage
  .\whyfy.exe --version   show the version

When Whyfy says "Wi-Fi unavailable"
------------------------------------
"Wi-Fi unavailable" (with "No adapter or service" under it) means Windows
reported no usable Wi-Fi radio: either there is no Wi-Fi adapter, or the
WLAN AutoConfig service is not running. Whyfy does not guess which one.
While this lasts Whyfy does not scan or reconnect, Auto switch pauses, and
--scan fails with "Scan failed: Wi-Fi unavailable: no adapter found or the
Wi-Fi service is not running". Check that a Wi-Fi adapter is enabled and
that the WLAN AutoConfig service is running; Whyfy picks the radio up again
on its own. This is different from "Wi-Fi is off", which means a radio is
present but switched off.

Configuration and logs
----------------------
Whyfy reads its optional settings file from
  %APPDATA%\Whyfy\config.json
The app does NOT create the %APPDATA%\Whyfy folder. If you want to use the
example config, create that folder yourself before copying the file:
1. Press Windows key + R, type %APPDATA% and press Enter.
2. Make a new folder named Whyfy.
3. Copy config.example.json into that folder and rename the copy to
   config.json.
Or in PowerShell:
  New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
  Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
Edit that file to change the scan interval, signal threshold, cooldown,
whitelist or number of confirmations. If the file is missing, Whyfy silently
uses its defaults. If the file exists but is invalid, Whyfy still uses its
defaults and shows a notice in the popover saying what was wrong.

Logs and running state are kept in %LOCALAPPDATA%\Whyfy (the log file is
%LOCALAPPDATA%\Whyfy\Logs\whyfy.log). The Logs button in the popover opens it.

How to remove Whyfy completely
------------------------------
1. Open the popover from the tray icon and turn Start at login OFF. This
   removes Whyfy from the Windows startup list.
2. Click Quit in the popover.
3. Delete the folder where you unzipped Whyfy (whyfy.exe, readme.txt,
   config.example.json and LICENSE).
4. Optionally delete your settings folder %APPDATA%\Whyfy and your logs and
   state folder %LOCALAPPDATA%\Whyfy.
There is no installer and no uninstall entry in Windows Settings. If you
turned Start at login on and deleted the app without turning it off first,
remove the "Whyfy" value under
HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run.
