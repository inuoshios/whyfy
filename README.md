# Whyfy

A macOS Wi-Fi switcher written in [Blood](https://github.com/anomalyco/blood).
It lives in the menu bar, watches your current Wi-Fi connection, and switches to a
stronger saved network when reception gets weak. It reconnects automatically when
the connection drops.

Whyfy 1.0 is a full rewrite of the Go version. It is one menu bar app that can
start at login; there is no separate daemon to run or keep out of the way.

## Requirements

- macOS 15 or newer on Apple Silicon (developed and tested on macOS 27.2)
- Blood 0.0.27 or newer and Xcode Command Line Tools
- A local code-signing identity so macOS keeps the Location permission across rebuilds

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

## Install

With Homebrew (the same tap-style install as Switchblade). Homebrew 7 asks you to
trust a third-party tap once:

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

Or download the DMG or ZIP from
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) and drag `Whyfy.app`
to Applications. Builds are currently signed with a local certificate rather than
notarized; the Homebrew cask clears the quarantine flag for you. For a direct
download, right-click `Whyfy.app` and choose **Open** the first time.

## Build from source

```sh
make cert       # one-time: creates the "Whyfy Local Dev" signing identity
make test       # 39 tests, no Wi-Fi needed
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

## Menu bar

Click the `∞` status item (with a small signal-bars glyph) to open the Whyfy popover.
The title shows `∞ −46` (current RSSI), `∞ ?` (not connected or blocked) or `∞ off`
(Wi-Fi is off).

The popover is a frosted glass panel that follows the system light or dark appearance:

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

The rules live in `core.blood` and are independent of macOS. Each scan gives one
observation; the monitor returns either "do nothing" or "join this SSID".

1. **Wi-Fi is off**: Whyfy never turns Wi-Fi on, switches, or scans. The menu says
   Wi-Fi is off until you turn it back on.
2. **Failed join backoff**: after a failed join it waits 30 s, doubling per failure up
   to 5 minutes. Scans pause during backoff; manual actions still work.
3. **Disconnected**: join the strongest allowed network in the scan immediately.
   Cooldown does not delay reconnecting.
4. **Connected**: upgrade only when all of these hold:
   - the strongest allowed network is a different SSID;
   - its signal is at least `switch_threshold_dbm` better (a current RSSI of 0 counts
     as unknown and skips the comparison);
   - the cooldown after the last successful join has passed;
   - it was the strongest allowed network on `confirm_scans` consecutive scans.

Allowed networks are the **whitelist** when non-empty, otherwise your **saved macOS
networks**. RSSI 0 entries, empty names and `<redacted>` names are never candidates.
Duplicate SSIDs collapse to their strongest BSSID.

## Configuration

Optional file: `~/.whyfy.json` (the keys match the Go version; the path is Whyfy's own).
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

Durations accept Go-style strings such as `"300ms"`, `"1m30s"`, `"1.5s"` and
`"1h"`. Numbers are seconds.

A whitelist entry must also be a saved network in macOS to be joined without a
password; the whitelist only narrows what Whyfy is allowed to pick.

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

`--enable-login` and `--disable-login` are used by `make install`/`uninstall`; run
them through `~/Applications/Whyfy.app/Contents/MacOS/whyfy`.

## Why the Go version failed, and what changed

| Go version | Blood version |
|---|---|
| Never got Location permission, so macOS hid SSIDs; it could not match scanned signal strengths to saved networks | Requests Location access at launch with a usage description and shows a clear denied state with a Settings shortcut |
| With redacted names, a zero-signal fallback list could pick a network that was not nearby; a fallback parser also expected different indentation | Trusts CoreWLAN names only with permission; ignores `<redacted>`, empty and RSSI 0 entries |
| Joined saved WPA networks via passwordless CoreWLAN (`-3900`) and `networksetup -setairportnetwork` (also `-3900` on macOS 27) | Joins saved personal networks through the private CoreWiFi path the system Wi-Fi UI uses (`airportd` supplies the stored password); feature-checked, with `networksetup` fallback for older macOS |
| Turned Wi-Fi off and back on after a failed join; could re-enable Wi-Fi the user turned off | Never changes Wi-Fi power; reconnects on its own; backs off on failure |
| Blocking scan and join ran on the UI thread, including a join that could wait over a minute in the click handler | CoreWLAN scans and joins run in native background jobs polled by the Blood main loop; AppKit stays responsive |
| Turning Auto switch off did not stop an in-flight attempt; retries could overlap | One job at a time; disabling Auto switch cancels pending decisions; jobs are queued or replaced deliberately |
| No confirmation, failures could retry every scan | Threshold + cooldown + `confirm_scans`; exponential failure backoff |
| Config errors exited a background process; `0` threshold silently became 10 | Invalid values rejected with a message; app falls back to defaults with a visible note; strict validation ranges |
| Menu bar app and daemon could run together and fight over Wi-Fi | Single app with a single-instance guard |
| Hard-coded `/tmp` logs and one legacy config path | Logs in `~/Library/Logs/Whyfy/`, state in `~/Library/Application Support/Whyfy/`, config at `~/.whyfy.json` |

## Architecture

Written in Blood (`.blood` files) with two small Objective-C files for macOS APIs.

```text
.
├── main.blood              # entry: runs the app or dispatches CLI modes
├── app.blood               # main-thread event loop, job state, popover UI model
├── core.blood              # pure switching policy (no OS calls)
├── config.blood            # JSON config parsing, duration parsing, validation
├── platform.blood          # typed wrappers over the C bridge
├── paths.blood             # file locations under $HOME
├── protocol.blood          # JSON scan result (CLI) and popover UI model
├── cli.blood               # --status, --scan, login-item helpers
├── core_tests.blood        # 23 switching and ranking rule tests
├── config_tests.blood      # 16 config and duration tests
├── native/whyfy.m          # CoreLocation, CoreWLAN, CoreWiFi join, logs, login item
├── native/whyfy_ui.m       # custom AppKit popover: drawing, hit testing, status item
├── install/
│   ├── app/Info.plist      # LSUIElement app bundle metadata + Location usage text
│   └── config.example.json
├── scripts/make-signing-cert.sh
├── Makefile
└── package.blood           # Blood manifest, FFI symbols, frameworks, native source
```

Blood handles every decision, the loop, UI state and the CLI. Every frame Blood
encodes a `UiModel` (hero text, signal history, auto caption, ranked rows, notice) as
JSON and passes it to `wf_ui_update`; the native popover only draws that model and
reports clicks back as a bitmask. It has no switching logic. Our own `extern service`
declarations match the C ABI directly, so the project does not depend on Blood's
`objc` package (which is workspace-only and refused for external packages at the time
of writing).

Scans and joins use opaque handles created by the bridge and polled from Blood with
`ui_pump` keeping the run loop alive in between. `monitor.decide` stays pure, which
is why the switching rules are tested without real Wi-Fi.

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
  quarantine after installation. To get Gatekeeper-clean downloads like Switchblade,
  build with a Developer ID Application identity (`SIGN_ID`, `SIGN_FLAGS="--timestamp
  --options runtime"`), notarize with `NOTARIZE=1 NOTARY_PROFILE=... make package`,
  and publish the resulting DMG to the same release.
- **Start at login** uses `SMAppService`. If macOS reports "requires approval", approve
  Whyfy under System Settings → General → Login Items.
- **The status file can be stale** if the app is killed rather than quit; `--status`
  prints what is there until the app runs again.
- **Tests cover the rules and config, not live Wi-Fi.** Live behavior verified on the
  development Mac: Location permission across rebuilds, real SSID/RSSI scans,
  automatic reconnect after disconnection, and CLI status/scan against the running app.
