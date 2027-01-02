English | [简体中文](docs/readme/README.zh-CN.md) | [Español](docs/readme/README.es.md) | [Français](docs/readme/README.fr.md) | [Português (Brasil)](docs/readme/README.pt-BR.md) | [Deutsch](docs/readme/README.de.md) | [日本語](docs/readme/README.ja.md)

# Whyfy

A Wi-Fi switcher written in [Blood](https://github.com/anomalyco/blood) for
macOS, Linux and Windows. It lives in the menu bar on macOS and in the system
tray on Linux and Windows, watches your current Wi-Fi connection, and switches to
a stronger saved network when reception gets weak. It reconnects automatically
when the connection drops.

| System | How to install | Status |
|---|---|---|
| macOS 15+ (Apple Silicon) | Homebrew cask, curl installer, or DMG/ZIP from [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Stable |
| Linux x64 | `.deb` or `.tar.gz` from [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | New |
| Windows 10 and 11 (x64) | `.zip` from [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Experimental |

Whyfy is one app that can start at login; there is no separate daemon to run or
keep out of the way.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/popover-dark.png">
    <img src="docs/popover-light.png" width="436" alt="The Whyfy popover, showing the current network and its signal, the Auto switch toggle and saved networks nearby">
  </picture>
</p>

## Requirements

### macOS

- macOS 15 or newer on Apple Silicon (developed and tested on macOS 27.2)
- Blood 0.0.27 or newer and Xcode Command Line Tools
- A local code-signing identity so macOS keeps the Location permission across rebuilds

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

### Linux x64

- x86-64 Linux with glibc 2.35 or newer and GLib 2.72 or newer
- GTK 3 (3.24.33 or newer), GIO, Cairo/Pango and libsystemd
- NetworkManager managing the Wi-Fi adapter
- Runs on Ubuntu 22.04 and 24.04, Debian 12 and 13, and Fedora 45

### Windows 10 and 11 (x64)

- Windows 10 or 11 on x64
- The free Microsoft Visual C++ Redistributable (x64), linked below under
  [Install](#windows-10-and-11-x64)

## Install

### Install with an AI agent

To have an AI coding agent install or upgrade Whyfy, copy this prompt:

> Install Whyfy for me on this computer. Follow the instructions at
> https://raw.githubusercontent.com/inuoshios/whyfy/main/INSTALL.md
> and report the installed version, what you verified and what I still need to do.

### macOS (Apple Silicon)

With Homebrew. Recent Homebrew versions ask you to trust a third-party tap once:

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

Or install with curl. This downloads the latest GitHub release, verifies its
SHA-256 checksum, installs `Whyfy.app` to `/Applications` (or `~/Applications` if
that is not writable), clears the quarantine flag, links the `whyfy` CLI and opens
the app:

```sh
curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
```

The installer also accepts `WHYFY_VERSION=1.1.1` to pin a release and
`WHYFY_NO_OPEN=1` to skip opening the app.

Or download the DMG or ZIP from
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) and drag `Whyfy.app`
to Applications. Builds are currently signed with a local certificate rather than
notarized; the Homebrew cask and curl installer clear the quarantine flag for you.
For a manual download, right-click `Whyfy.app` and choose **Open** the first time.

### Linux x64

Download the latest release from
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) and check it
against its `.sha256` file first. Use `whyfy_<version>_amd64.deb` on Ubuntu and
Debian, or `whyfy-<version>-linux-x64.tar.gz` on any supported distribution,
including Fedora. Whyfy uses NetworkManager to read and join networks, and joins
only connections already saved in NetworkManager.

From the `.deb`:

```sh
sudo apt install ./whyfy_<version>_amd64.deb
```

That installs `/usr/bin/whyfy`, a desktop entry and the documentation. Start
Whyfy from the application menu, or run:

```sh
/usr/bin/whyfy
```

Upgrade to a newer release by quitting Whyfy, downloading the new `.deb` and
running `sudo apt install ./whyfy_<new-version>_amd64.deb`. Remove it with:

```sh
sudo apt remove whyfy
```

Removing the package keeps your configuration and logs. If start at login was
on, turn it off before removing, or delete `~/.config/autostart/whyfy.desktop`;
the entry is skipped while `/usr/bin/whyfy` is missing and works again after a
reinstall.

From the `.tar.gz`:

```sh
tar -xzf whyfy-<version>-linux-x64.tar.gz
cd whyfy-<version>-linux-x64
./install.sh
```

`install.sh` installs for the current user under `~/.local` and needs no root.
Start Whyfy from the application menu, or run:

```sh
~/.local/bin/whyfy
```

Upgrade by quitting Whyfy, extracting the new archive and running `./install.sh`
again. Remove it by quitting Whyfy and running `./uninstall.sh` from the
extracted archive. `uninstall.sh` removes the installed files and the autostart
entry, and keeps `~/.config/whyfy` and `~/.local/state/whyfy`. Both scripts
refuse to run as root.

Start at login is toggled in the popover, or with:

```sh
whyfy --enable-login
whyfy --disable-login
```

For the `.deb`, use `/usr/bin/whyfy --enable-login` and
`/usr/bin/whyfy --disable-login`; for the tarball, use `~/.local/bin/whyfy` if
that directory is not on your `PATH`. The autostart entry is
`~/.config/autostart/whyfy.desktop`.

Configuration is read from `~/.config/whyfy/config.json` (or
`$XDG_CONFIG_HOME/whyfy/config.json` when `XDG_CONFIG_HOME` is an absolute path).
Logs are written to `~/.local/state/whyfy/logs/whyfy.log` (or
`$XDG_STATE_HOME/whyfy/logs/whyfy.log` when `XDG_STATE_HOME` is an absolute
path). The example config is at
`~/.local/share/whyfy/config.example.json` for the tarball and
`/usr/share/doc/whyfy/config.example.json` for the `.deb`:

```sh
mkdir -p ~/.config/whyfy
cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json
```

For the `.deb`, run
`cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json` instead.

Tray and desktop notes:

- On GNOME the tray needs the AppIndicator extension (Ubuntu has it). From the
  published behaviour of these desktops, one click opens the tray menu and a
  double click opens the popover on GNOME; on KDE and similar desktops, one
  click opens the popover. These click actions are expected, not tested in a
  real desktop session.
- On Wayland the desktop decides where the popover appears.
- If a saved password is wrong or missing, the desktop may ask for it.
- NetworkManager reports signal strength as a 0–100 quality value. Whyfy maps
  that to -100 to -40 dBm, so signals stronger than about -40 dBm all read as -40.
- If no tray host is available, the popover opens as a normal window instead.

### Windows 10 and 11 (x64)

Download `whyfy-<version>-windows-x64.zip` from
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) and check it
against its `.sha256` file first. The zip contains `whyfy.exe`, `readme.txt`,
`config.example.json` and `LICENSE`.

Whyfy needs the free Microsoft Visual C++ Redistributable (x64). It is not
included in the zip, though many Windows PCs already have it. If it is missing,
Windows shows an error saying `VCRUNTIME140.dll was not found` and `whyfy.exe`
does not start. Install it from Microsoft's official link:

<https://aka.ms/vc14/vc_redist.x64.exe>

The Windows build is not code-signed. When you start `whyfy.exe`, Microsoft
Defender SmartScreen may show "Windows protected your PC" or say it prevented an
unrecognized app from starting. Click **More info**, then **Run anyway**. Your
browser may also warn that the file is not commonly downloaded; keep it only if
you downloaded it from this project's GitHub Releases.

Unzip the whole folder and run `whyfy.exe`. A tray icon appears in the
notification area (you may need to click the small arrow near the clock). Click
the icon to open the popover, where you can turn Auto switch on or off, scan now,
reconnect, turn Start at login on or off, open the log file, or quit. Whyfy never
turns Wi-Fi on or off.

On Windows 11 24H2 and later, Windows may ask you to allow Location access before
Whyfy can read Wi-Fi network names. If the popover shows a Location button, click
it and allow Location access for Whyfy.

Configuration is optional at `%APPDATA%\Whyfy\config.json`. Whyfy does not create
the `%APPDATA%\Whyfy` folder; create it before copying the example:

```powershell
New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
```

Logs and running state are kept in `%LOCALAPPDATA%\Whyfy`; the log file is
`%LOCALAPPDATA%\Whyfy\Logs\whyfy.log`. The Logs button in the popover opens it.

To remove Whyfy:

1. Open the popover from the tray icon and turn Start at login off.
2. Click Quit in the popover.
3. Delete the folder where you unzipped Whyfy.
4. Optionally delete `%APPDATA%\Whyfy` and `%LOCALAPPDATA%\Whyfy`.

There is no installer and no uninstall entry in Windows Settings. If you turned
Start at login on and deleted the app without turning it off first, remove the
`Whyfy` value under
`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

## Wi-Fi unavailable

On Linux and Windows, Whyfy shows **Wi-Fi unavailable** (with **No adapter or
service** under it) when it finds no usable Wi-Fi adapter or the Wi-Fi service is
not running: NetworkManager on Linux, WLAN AutoConfig on Windows. Whyfy does not
guess which one. While this lasts Whyfy does not scan or reconnect, Auto switch
pauses, and `whyfy --scan` fails with `Scan failed: Wi-Fi unavailable: no adapter
found or the Wi-Fi service is not running`. Check that a Wi-Fi adapter is enabled
and that NetworkManager or the WLAN AutoConfig service is running; Whyfy picks
the radio up again on its own. This is different from **Wi-Fi is off**, which
means a radio is present but switched off.

## Verify downloads

The download files have a `.sha256` file with the SHA-256 hash and file name.
Check the download before you run or install it. If the hash does not match,
delete the download and get it again.

On Linux, put the download and its `.sha256` file in the same folder and run:

```sh
sha256sum -c whyfy_<version>_amd64.deb.sha256
sha256sum -c whyfy-<version>-linux-x64.tar.gz.sha256
```

On macOS:

```sh
shasum -a 256 -c Whyfy-<version>-macos-arm64.zip.sha256
shasum -a 256 -c Whyfy-<version>-macos-arm64.dmg.sha256
```

The curl installer runs this check for you.

On Windows, in PowerShell:

```powershell
Get-FileHash .\whyfy-<version>-windows-x64.zip -Algorithm SHA256
```

Or in Command Prompt:

```text
certutil -hashfile whyfy-<version>-windows-x64.zip SHA256
```

The hash must match the first part of `whyfy-<version>-windows-x64.zip.sha256`,
ignoring upper/lower case and spaces.

## Build from source

### macOS

```sh
make cert       # one-time: creates the "Whyfy Local Dev" signing identity
make test       # 94 tests; a Mac runs 88 and skips 6 for Linux and Windows
make install    # builds, installs to ~/Applications, enables start at login, launches
make package    # builds dist/: DMG, ZIP, checksums and the rendered Homebrew cask
```

`make install` puts the app in `~/Applications/Whyfy.app`, puts the CLI in
`~/.local/bin/whyfy`, registers Whyfy as a login item and opens it. If macOS
asks for Location access on first launch, click **Allow**. If macOS says the login
item needs approval, approve it in **System Settings → General → Login Items**.

Other targets:

| Target | What it does |
|---|---|
| `make run` | Builds `build/Whyfy.app` and launches it (for development) |
| `make check` | `blood check` and `blood lint` |
| `make logs` | Follows `~/Library/Logs/Whyfy/whyfy.log` |
| `make uninstall` | Disables start at login, quits, removes the app and CLI; keeps config and logs |
| `make package` | Builds the DMG/ZIP release artifacts and Homebrew cask under `dist/` |
| `make clean` | Removes `build/` and the stray root binary |

### Linux x64

Install Blood 0.0.27 or newer, Clang 16 or newer, and the GTK 3 and libsystemd
development headers. On Ubuntu and Debian:

```sh
sudo apt-get update
sudo apt-get install libgtk-3-dev libsystemd-dev
blood test
blood build whyfy.main --release --target linux-x64 -o build/whyfy
./build/whyfy --version
```

The include paths in `package.blood` fit Debian and Ubuntu only; a build on
Fedora fails on `glibconfig.h`. On other distributions, use the release
`.tar.gz` or build with `scripts/build-linux-release.sh`, which builds in an
Ubuntu 22.04 container with Clang 18 (needs Docker), so one binary runs on
Ubuntu 22.04 and Debian 12 as well as newer distributions. On Linux x86_64,
`scripts/package-linux.sh build/whyfy` builds the `.tar.gz`, the `.deb` and
their `.sha256` files under `dist/linux/`.

### Windows x64

CI builds on a Windows runner with Clang/LLVM, the Visual Studio C++ tools and
the Windows SDK, using the pinned Blood 0.0.27. Install Blood 0.0.27 or newer and
those tools, then run from the repository root:

```powershell
blood test
blood build whyfy.main --release --target windows-x64 -o build/whyfy.exe
./build/whyfy.exe --version
```

The Windows native C tests run with:

```powershell
pwsh -File native/windows/tests/run_tests.ps1
```

`./scripts/package-windows.ps1 -Exe build/whyfy.exe -OutDir dist` packages the
download as `dist/whyfy-<version>-windows-x64.zip` with its `.sha256` file.

## Menu bar

Click the `∞` status item (with a small signal-bars glyph) to open the Whyfy popover.
The title shows `∞ −46` (current RSSI), `∞ ?` (not connected or blocked) or `∞ off`
(Wi-Fi is off).

The popover follows the system light or dark appearance. It is almost solid, with a
theme-coloured base over a slight glass hint so text stays readable over any window:

- **Current network card**: Wi-Fi orb with a mood dot, network name, signal mood,
  security and PHY mode, large RSSI, and a 16-second signal sparkline. Colour shifts
  from teal to warm amber when the signal is weak.
- **Scan now / Reconnect tiles**: refresh nearby networks, or join the strongest
  allowed network immediately (works even with Auto switch off).
- **Auto switch card**: toggle automatic switching; its caption shows what Whyfy is
  doing (`watching saved networks`, `switching to Home 5G`, `stronger network found`,
  `monitoring only`).
- **Saved nearby list**: the three strongest allowed networks in the latest scan,
  with signal bars, RSSI and status pills (`Connected`, `Best`). While upgrading, the
  target row shows how much stronger it is and whether it is confirming or joining.
- **Start at login pill**: toggles the login item.
- **Logs button and Quit pill**.
- **Permission card**: appears instead of the live content when Location access is
  missing or denied, with an **Open Location Settings…** button.

Short-lived notices (join results, scan results, config errors) appear as a small
pill above the footer. Scanning and joining never block the popover: a join keeps
updating it and a second join cannot start until the first finishes.

## How switching works

The rules live in `core.blood` and are independent of the operating system. Each
scan gives one observation; the monitor returns either "do nothing" or "join
this SSID".

1. **Wi-Fi is off**: Whyfy never turns Wi-Fi on, switches, or scans. The menu says
   Wi-Fi is off until you turn it back on.
2. **Failed join backoff**: after a failed join it waits 30 s, doubling per failure up
   to 5 minutes. Scans pause during backoff; manual actions still work.
3. **Disconnected**: join the strongest allowed network in the scan immediately.
   Cooldown does not delay reconnecting.
4. **Connected**: upgrade only when all of these hold:
   - the strongest allowed network is a different SSID;
   - it is at least `switch_threshold_dbm` better than the current network **on the
     same scan scale**: both values come from the scan, using each network's strongest
     BSSID. The live interface reading is on a different scale and is never compared
     with scan values. If the current SSID is missing from the scan (or has only RSSI
     0), that scan neither switches nor counts as a confirmation and any pending
     candidate resets;
   - the cooldown after the last successful join has passed;
   - it was the strongest allowed network on `confirm_scans` consecutive scans.

Allowed networks are the **whitelist** when non-empty, otherwise your **saved system
networks** (saved macOS networks, NetworkManager connections on Linux, or saved
Wi-Fi profiles on Windows). RSSI 0 entries, empty names and `<redacted>` names are
never candidates. Duplicate SSIDs collapse to their strongest BSSID.

The connected network's RSSI is shown as one value everywhere: menu bar title, hero
card, its row in Saved nearby, the sparkline history and `whyfy --status`. It uses the
current network's strongest reading from the latest scan when that scan contains it,
and falls back to the live interface reading otherwise. The sparkline history restarts
when the connected SSID or that source changes, so it never plots mixed scales.

## Configuration

Optional file:

| System | Path |
|---|---|
| macOS | `~/.whyfy.json` |
| Linux | `~/.config/whyfy/config.json` (`$XDG_CONFIG_HOME/whyfy/config.json` when `XDG_CONFIG_HOME` is an absolute path) |
| Windows | `%APPDATA%\Whyfy\config.json` |

On Windows, Whyfy does not create the `%APPDATA%\Whyfy` folder; create it before
copying `config.example.json`. The Linux tarball installs the example at
`~/.local/share/whyfy/config.example.json` and the `.deb` at
`/usr/share/doc/whyfy/config.example.json`.

Missing keys use the defaults below. Unknown keys are ignored. Invalid values are
rejected: Whyfy logs the reason, shows "Config error: using defaults" in the menu
for 30 seconds, and runs with defaults.

```json
{
  "scan_interval": "5s",
  "switch_threshold_dbm": 10,
  "cooldown_period": "5m",
  "whitelist": [],
  "confirm_scans": 3,
  "apple_provider": false
}
```

| Field | Default | Valid values | Meaning |
|---|---|---|---|
| `scan_interval` | `"5s"` | `250ms` to `1h`, or seconds as a number | Time between scans |
| `switch_threshold_dbm` | `10` | integer `1`–`60` | Minimum RSSI gain to justify an upgrade |
| `cooldown_period` | `"5m"` | `1s` to `24h`, or seconds as a number | Wait after a successful join before another upgrade |
| `whitelist` | `[]` | up to 64 SSIDs, each 1–32 bytes | Only these SSIDs may be joined; empty means use saved networks |
| `confirm_scans` | `3` | integer `1`–`20` | Consecutive stronger scans before an upgrade |
| `apple_provider` | `false` | boolean | Accepted for old configs and ignored |

Durations accept strings such as `"300ms"`, `"1m30s"`, `"1.5s"` and
`"1h"`. Numbers are seconds.

A whitelist entry must also be a saved network in the system to be joined without
a password: a saved macOS network, a saved NetworkManager connection on Linux, or
a saved Wi-Fi profile on Windows. The whitelist only narrows what Whyfy is
allowed to pick.

## CLI

The CLI never touches Wi-Fi itself; it talks to the running app.

```sh
whyfy --status      # current status from the app
whyfy --scan        # asks the app to scan; prints nearby networks
whyfy --help
whyfy --version
```

`--scan` writes a request to `~/Library/Application Support/Whyfy/scan.request`
and waits up to 20 seconds for the app's result. If the app is not running it says so.
`--status` prints `~/Library/Application Support/Whyfy/status.txt`, which the app
removes on Quit.

On Linux those files are `~/.local/state/whyfy/scan.request` and
`~/.local/state/whyfy/status.txt` (`$XDG_STATE_HOME/whyfy` when it is an absolute
path). On Windows they are `%LOCALAPPDATA%\Whyfy\scan.request` and
`%LOCALAPPDATA%\Whyfy\status.txt`. In PowerShell, run `.\whyfy.exe` from the
folder with `whyfy.exe`; in Command Prompt, run `whyfy`.

`--enable-login` and `--disable-login` are used by `make install`/`uninstall`; run
them through `~/Applications/Whyfy.app/Contents/MacOS/whyfy`. On Linux they enable
or disable the XDG autostart entry; on Windows, turn Start at login on or off in
the popover.

## Architecture

Written in Blood (`.blood` files) with small native bridges: two Objective-C
files for macOS APIs and C files for Linux and Windows APIs.

```text
.
├── main.blood              # entry: runs the app or dispatches CLI modes
├── app.blood               # main-thread event loop, job state, popover UI model
├── core.blood              # pure switching policy (no OS calls)
├── config.blood            # JSON config parsing, duration parsing, validation
├── platform.blood          # typed wrappers over the C bridge
├── paths.blood             # file locations under $HOME (per OS)
├── protocol.blood          # JSON scan result (CLI) and popover UI model
├── cli.blood               # --status, --scan, login-item helpers
├── app_tests.blood         # 9 app startup, refresh and CLI request tests
├── core_tests.blood        # 28 switching, RSSI scale and ranking rule tests
├── config_tests.blood      # 16 config and duration tests
├── paths_tests.blood       # 20 per-OS path resolution tests
├── runtime_tests.blood     # 20 runtime loop and startup tests
├── version_tests.blood     # 1 VERSION consistency test
├── LICENSE                 # MIT license
├── native/whyfy.m          # CoreLocation, CoreWLAN, CoreWiFi join, logs, login item
├── native/whyfy_ui.m       # custom AppKit popover: drawing, hit testing, status item
├── native/whyfy_mac_theme.h  # macOS popover palette shared with the contrast test
├── native/whyfy_panel_toggle.h  # menu-bar panel toggle and hit-testing policy
├── native/linux/           # NetworkManager backend, GTK popover, StatusNotifierItem tray
├── native/windows/         # Native WLAN backend, Win32 popover, tray icon
├── tests/
│   ├── macos-contrast/contrast_test.c  # macOS popover contrast regression check
│   └── macos-toggle/toggle_test.c      # macOS menu-bar panel toggle policy check
├── .github/
│   └── CODEOWNERS          # repository owner
├── packaging/
│   ├── homebrew/whyfy.rb
│   ├── linux/              # .deb and tarball metadata, readmes, install/uninstall
│   └── windows/readme.txt
├── install/
│   ├── app/Info.plist      # LSUIElement app bundle metadata + Location usage text
│   └── config.example.json
├── scripts/
│   ├── make-signing-cert.sh
│   ├── install.sh
│   ├── package-macos.sh
│   ├── build-linux-release.sh
│   ├── package-linux.sh
│   └── package-windows.ps1
├── Makefile
└── package.blood           # Blood manifest, FFI symbols, frameworks, native source
```

Blood handles every decision, the loop, UI state and the CLI. Every frame Blood
encodes a `UiModel` (hero text, signal history, auto caption, ranked rows, notice) as
JSON and passes it to `wf_ui_update`; the native popover only draws that model and
reports clicks back as a bitmask. It has no switching logic. The Linux UI is GTK 3
with Cairo/Pango drawing and a StatusNotifierItem tray over GIO D-Bus; the Windows
UI is Win32 with Direct2D/DirectWrite drawing and a notification-area icon. Our own
`extern service` declarations match the C ABI directly, so the project does not
depend on Blood's `objc` package (which is workspace-only and refused for external
packages at the time of writing).

Scans and joins use opaque handles created by the bridge and polled from Blood with
`ui_pump` keeping the run loop alive in between. `monitor.decide` stays pure, which
is why the switching rules are tested without real Wi-Fi.

## What was tested

- **macOS:** on real hardware. Live behavior was verified on the development Mac:
  Location permission across rebuilds, real SSID/RSSI scans, automatic reconnect
  after disconnection, automatic switching between two saved networks in both
  directions, and CLI status/scan against the running app.
- **Linux:** with simulated Wi-Fi (`mac80211_hwsim` radios and hostapd) and the
  real NetworkManager on a virtual screen (Xvfb). Linux was not tested on real
  Wi-Fi hardware or in a real desktop session. The release binary was checked on
  Ubuntu 22.04 and 24.04, Debian 12 and 13 and Fedora 45, and the packages were
  installed, upgraded and removed on Ubuntu 24.04.
- **Windows:** with simulated Wi-Fi only, on build machines with no Wi-Fi adapter.
  Windows was not tested on a real Wi-Fi PC.

Bug reports are welcome at
[github.com/inuoshios/whyfy/issues](https://github.com/inuoshios/whyfy/issues).
Please include the Whyfy version (`whyfy --version`), your operating system and
desktop or Windows version, what you did, what happened, and the relevant log
lines. Remove or replace Wi-Fi network names (SSIDs), BSSIDs and any personal
details before posting logs or screenshots.

## Known limits

- **CoreWiFi is a private framework.** It was verified on macOS 27.2. It can change or
  disappear in any macOS update. Whyfy checks every class and selector before use
  and falls back to `networksetup`; if neither can join, the failure is logged with
  backoff. Only saved, system-mode personal (PSK) networks are eligible for the
  private path.
- **Location permission is tied to the signature.** Ad-hoc signing loses the grant on
  every rebuild, which is why the app is signed with the local certificate from
  `make cert`. Removing the certificate or changing the bundle identifier means
  approving Location access again.
- **Release builds are not notarized yet.** This Mac has no Apple Developer ID
  certificate, so the DMG/ZIP use the local certificate and the Homebrew cask removes
  quarantine after installation. To get Gatekeeper-clean downloads, build with a
  Developer ID Application identity (`SIGN_ID`, `SIGN_FLAGS="--timestamp --options
  runtime"`), notarize with `NOTARIZE=1 NOTARY_PROFILE=... make package`, and publish
  the resulting DMG to the same release.
- **Start at login** uses `SMAppService`. If macOS reports "requires approval", approve
  Whyfy under System Settings → General → Login Items.
- **The status file can be stale** if the app is killed rather than quit; `--status`
  prints what is there until the app runs again.
- **A failed Linux join can block long enough for `--scan` to time out.** Returning
  to the old network after a failed join can take up to about 15 s. If
  `whyfy --scan` times out during such a join, run it again.
- **Real Linux and Windows Wi-Fi hardware is untested.** Linux was tested with
  simulated radios and Windows with simulated Wi-Fi only.
- **Tests cover the rules and config, not live Wi-Fi.** Live behavior verified on the
  development Mac: Location permission across rebuilds, real SSID/RSSI scans,
  automatic reconnect after disconnection, automatic switching between two saved
  networks in both directions, and CLI status/scan against the running app.

## License

MIT. See [LICENSE](LICENSE).

## Contributing

For larger changes, open an issue first. To send a change, fork the repository and
open a pull request against `main`. Every check must pass, and the owner approves
before merging. Do not put real network names in code, logs or screenshots.
Translations live in `docs/readme`; a change to the English README need not update
them all in the same pull request.
