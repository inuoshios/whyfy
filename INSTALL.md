# Installing Whyfy

Instructions for an AI coding agent installing Whyfy for its user. A person can
follow them too. Work through the sections in order.

- Ask the user before `sudo`, trusting a Homebrew tap, clearing a quarantine
  flag, or anything else listed in [Ask the user first](#3-ask-the-user-first).
- Never disable Gatekeeper, SmartScreen, Windows Defender or any other security
  protection system-wide.
- Never toggle, disconnect or join Wi-Fi to test Whyfy. Never print Wi-Fi
  network names (SSIDs) or BSSIDs in your report: `--status` output contains
  them.
- Stop and tell the user if a check fails or the system is unsupported. Do not
  work around a failed check.

## 1. Detect the system and check support

Run the block for the user's operating system. Stop and tell the user if it
fails.

### macOS

```sh
[ "$(uname -s)" = "Darwin" ] || { echo "Not macOS." >&2; exit 1; }
[ "$(uname -m)" = "arm64" ] || { echo "Unsupported CPU: $(uname -m). Whyfy requires Apple Silicon (arm64); Intel Macs are not supported." >&2; exit 1; }
version="$(sw_vers -productVersion)"
major="$(printf '%s\n' "$version" | cut -d. -f1)"
[ "$major" -ge 15 ] 2>/dev/null || { echo "Unsupported macOS $version. Whyfy requires macOS 15 or newer." >&2; exit 1; }
printf 'macOS %s on %s: supported\n' "$version" "$(uname -m)"
```

Supported: macOS 15 or newer on Apple Silicon (`arm64`). Intel Macs and macOS
older than 15 are unsupported.

### Linux

```sh
[ "$(uname -s)" = "Linux" ] || { echo "Not Linux." >&2; exit 1; }
arch="$(uname -m)"
[ "$arch" = "x86_64" ] || { echo "Unsupported CPU: $arch. Whyfy requires x86-64 Linux." >&2; exit 1; }
if [ -r /etc/os-release ]; then . /etc/os-release; fi
printf 'OS: %s (ID=%s VERSION_ID=%s ID_LIKE=%s)\n' "${PRETTY_NAME:-unknown}" "${ID:-unknown}" "${VERSION_ID:-unknown}" "${ID_LIKE:-}"
glibc="$(getconf GNU_LIBC_VERSION 2>/dev/null | awk '{print $2}')"
if [ -z "$glibc" ]; then
    glibc="$(ldd --version 2>/dev/null | awk 'NR == 1 { print $NF }')"
fi
case "$glibc" in
    '' | *[!0-9.]*)
        echo "Could not determine the glibc version." >&2
        exit 1
        ;;
esac
if ! awk -v v="$glibc" 'BEGIN { split(v, a, "."); if (a[1] < 2 || (a[1] == 2 && (a[2] + 0) < 35)) exit 1 }'; then
    echo "Unsupported glibc $glibc. Whyfy requires glibc 2.35 or newer." >&2
    exit 1
fi
printf 'glibc %s: supported CPU and C library\n' "$glibc"
```

Supported: x86-64 Linux with glibc 2.35 or newer, GLib 2.72 or newer, GTK 3
(3.24.33 or newer), GIO, Cairo/Pango, libsystemd, and NetworkManager managing the
Wi-Fi adapter. Checked on Ubuntu 22.04 and 24.04, Debian 12 and 13, and Fedora
45. ARM Linux and glibc older than 2.35 are unsupported. If `/etc/os-release`
names another distribution or version, tell the user it is untested and stop
unless they confirm the requirements above are met; then use the `.tar.gz` path.

### Windows

```powershell
$osVersion = [System.Environment]::OSVersion.Version
$osVersion
(Get-CimInstance Win32_OperatingSystem).Caption
$arch = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture
$arch
if ($arch -ne 'X64') { throw "Unsupported CPU architecture: $arch. Whyfy requires Windows x64." }
if ($osVersion.Major -lt 10) { throw "Unsupported Windows version: $osVersion. Whyfy requires Windows 10 or 11." }
```

Supported: Windows 10 or 11 on x64 (`X64`). ARM Windows and 32-bit Windows are
unsupported. If the caption is not Windows 10 or 11, stop and tell the user.

## 2. Install (recommended path per system)

Before any command marked here, get the user's approval as described in
[Ask the user first](#3-ask-the-user-first).

### macOS: Homebrew cask

Ask the user to approve the tap trust and quarantine step first (section 3).
If Homebrew is not installed, stop and tell the user.

```sh
command -v brew >/dev/null 2>&1 || { echo "Homebrew is not installed; stop and tell the user." >&2; exit 1; }
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

- `brew trust inuoshios/tap` marks the `inuoshios/tap` tap as trusted in
  Homebrew's configuration.
- `brew install --cask inuoshios/tap/whyfy` resolves the latest cask, downloads
  its DMG, verifies the DMG against the cask's `sha256` before installing, and
  stops on a mismatch. It writes `/Applications/Whyfy.app`, links the `whyfy`
  command into Homebrew's bin directory (usually `/opt/homebrew/bin/whyfy`) to
  `/Applications/Whyfy.app/Contents/MacOS/whyfy`, and runs the cask postflight
  step that clears `com.apple.quarantine` on `/Applications/Whyfy.app`.
- Whyfy is signed with a local certificate, not notarized or signed by Apple.
  Configuration (`~/.whyfy.json`), logs (`~/Library/Logs/Whyfy`) and support
  files (`~/Library/Application Support/Whyfy`) are not created by the install.

### Linux Debian/Ubuntu: `.deb`

Use this when `/etc/os-release` has `ID=ubuntu` or `ID=debian` (or `ID_LIKE`
mentions Ubuntu/Debian). Ask the user to approve `sudo` first (section 3). The
block resolves the latest release version from GitHub, verifies the `.deb`
against its `.sha256` file, stops on a mismatch, and then installs it.

```sh
set -eu
latest="$(curl -fsSLI -o /dev/null -w '%{url_effective}' https://github.com/inuoshios/whyfy/releases/latest)" || { echo "Could not resolve the latest Whyfy release." >&2; exit 1; }
version="${latest##*/v}"
case "$version" in
    '' | *[!0-9.]* | .* | *. | *..*) echo "Could not determine a valid release version (got '$version')." >&2; exit 1 ;;
esac
tmp="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-install.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
asset="whyfy_${version}_amd64.deb"
base="https://github.com/inuoshios/whyfy/releases/download/v${version}"
curl -fsSL "$base/$asset" -o "$tmp/$asset"
curl -fsSL "$base/$asset.sha256" -o "$tmp/$asset.sha256"
(cd "$tmp" && sha256sum -c "$asset.sha256") || { echo "SHA-256 verification failed for $asset; not installing." >&2; exit 1; }
sudo DEBIAN_FRONTEND=noninteractive apt-get install -y "$tmp/$asset"
```

Downloads go to a temporary folder removed when the block exits. The package
installs system-wide: `/usr/bin/whyfy`, `/usr/share/applications/whyfy.desktop`,
icons under `/usr/share/icons/hicolor/`, `/usr/share/man/man1/whyfy.1.gz`, and
documentation under `/usr/share/doc/whyfy/` (`README.txt`, `copyright`,
`config.example.json`, `changelog.gz`). `apt-get` installs missing dependencies
from the configured repositories.

### Other supported Linux (including Fedora): `.tar.gz`

Use this on x86-64 Linux that is not Debian/Ubuntu, after the checks and
approval in sections 1 and 3. Run it as the normal user, not with `sudo`. It
resolves the latest release version, verifies the archive against its `.sha256`
file, stops on a mismatch, extracts it into a temporary folder, and runs
`install.sh`. `install.sh` refuses root and checks that the bundled binary runs
before installing.

```sh
set -eu
latest="$(curl -fsSLI -o /dev/null -w '%{url_effective}' https://github.com/inuoshios/whyfy/releases/latest)" || { echo "Could not resolve the latest Whyfy release." >&2; exit 1; }
version="${latest##*/v}"
case "$version" in
    '' | *[!0-9.]* | .* | *. | *..*) echo "Could not determine a valid release version (got '$version')." >&2; exit 1 ;;
esac
tmp="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-install.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
asset="whyfy-${version}-linux-x64.tar.gz"
base="https://github.com/inuoshios/whyfy/releases/download/v${version}"
curl -fsSL "$base/$asset" -o "$tmp/$asset"
curl -fsSL "$base/$asset.sha256" -o "$tmp/$asset.sha256"
(cd "$tmp" && sha256sum -c "$asset.sha256") || { echo "SHA-256 verification failed for $asset; not installing." >&2; exit 1; }
tar -xzf "$tmp/$asset" -C "$tmp"
"$tmp/whyfy-${version}-linux-x64/install.sh"
```

This installs for the current user under `~/.local` (or `$XDG_DATA_HOME` when it
is an absolute path): `~/.local/bin/whyfy`,
`~/.local/share/applications/whyfy.desktop` (pointing to that binary),
`~/.local/share/icons/hicolor/scalable/apps/whyfy.svg`,
`~/.local/share/icons/hicolor/256x256/apps/whyfy.png`,
`~/.local/share/man/man1/whyfy.1`, and
`~/.local/share/whyfy/config.example.json`. The temporary folder is removed
afterwards; to uninstall later, download and extract the same version again to
get `uninstall.sh`.

### Windows: `.zip`

Ask the user to accept the unsigned-app warning first (section 3). The block
resolves the latest release version, downloads the zip and its `.sha256` file,
stops on a mismatch, and extracts the four files to
`%LOCALAPPDATA%\Programs\Whyfy`.

```powershell
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$release = Invoke-RestMethod -Uri 'https://api.github.com/repos/inuoshios/whyfy/releases/latest' -Headers @{ 'User-Agent' = 'whyfy-install' }
$version = "$($release.tag_name)" -replace '^v', ''
if ($version -notmatch '^[0-9]+(\.[0-9]+)*$') { throw "Could not determine a valid release version (got '$version')." }
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('whyfy-install-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $tmp | Out-Null
try {
    $asset = "whyfy-$version-windows-x64.zip"
    $base = "https://github.com/inuoshios/whyfy/releases/download/v$version"
    $zip = Join-Path $tmp $asset
    $shaFile = "$zip.sha256"
    Invoke-WebRequest -UseBasicParsing -Uri "$base/$asset" -OutFile $zip
    Invoke-WebRequest -UseBasicParsing -Uri "$base/$asset.sha256" -OutFile $shaFile
    $expected = ((Get-Content -Raw -LiteralPath $shaFile).Trim() -split '\s+')[0].ToLowerInvariant()
    $actual = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $expected) { throw "SHA-256 mismatch for $asset; not installing." }
    $dest = Join-Path $env:LOCALAPPDATA 'Programs\Whyfy'
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    Expand-Archive -LiteralPath $zip -DestinationPath $dest -Force
    if (-not (Test-Path -LiteralPath (Join-Path $dest 'whyfy.exe'))) { throw 'whyfy.exe was not extracted.' }
    Get-ChildItem -LiteralPath $dest -Name
} finally {
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
}
```

Downloads go to a temporary folder removed when the block exits. It extracts
`whyfy.exe`, `readme.txt`, `config.example.json` and `LICENSE` to
`%LOCALAPPDATA%\Programs\Whyfy` and leaves no installer or registry entry. When
started, Whyfy writes logs and state to `%LOCALAPPDATA%\Whyfy`; optional
configuration is `%APPDATA%\Whyfy\config.json`.

## 3. Ask the user first

Do not run or approve these steps silently. Tell the user plainly what each one
does and get their agreement.

- **Linux `.deb`:** ask permission to use `sudo` and install Whyfy system-wide
  with `apt-get`. Never pipe a password or bypass `sudo`; if the user must type
  the password, let them run the command or approve it.
- **macOS Homebrew:** Whyfy is signed with a local certificate but is **not
  notarized or signed by Apple**. `brew trust inuoshios/tap` trusts the
  third-party tap `inuoshios/tap`, and the cask clears the quarantine flag on
  `/Applications/Whyfy.app`. Never disable Gatekeeper, never use
  `spctl --master-disable`, and never clear quarantine on other apps.
- **Windows:** Whyfy is **not code-signed** (not signed by Microsoft or any
  publisher). Microsoft Defender SmartScreen may
  show "Windows protected your PC" or "Microsoft Defender SmartScreen prevented
  an unrecognized app from starting". The user should click **More info**, then
  **Run anyway**; a browser may warn that the file is not commonly downloaded,
  so keep it only if it came from this project's GitHub Releases. Never disable
  SmartScreen or Windows Defender, never add an exclusion, and never remove the
  Mark-of-the-Web or change security registry settings to get past the warning.

## 4. What only the user can do

- **macOS Location access:** the user must launch Whyfy from `/Applications`
  and click **Allow** when macOS asks for Location access. If it was denied, the
  popover shows **Location access is off** (or **Location access is needed**)
  with an **Open Location Settings…** button; the user enables Whyfy under
  **System Settings → Privacy & Security → Location Services**. If macOS says
  the login item needs approval, the user approves Whyfy under
  **System Settings → General → Login Items**.
- **Windows Location access:** on Windows 11 24H2 and later, the user must allow
  Location access when Windows asks. If the popover shows a Location button, the
  user clicks it and allows Location access for Whyfy.
- **Windows Visual C++ runtime:** if `whyfy.exe` does not start and Windows says
  `VCRUNTIME140.dll was not found`, the user must install the free Microsoft
  Visual C++ Redistributable (x64) from Microsoft's official link:
  <https://aka.ms/vc14/vc_redist.x64.exe>. It is not included in the zip.
- **Linux GNOME tray:** on GNOME the tray needs the AppIndicator extension
  (Ubuntu includes it); the user installs or enables it if needed. If no tray
  host is available, the popover opens as a normal window instead.
- **Starting at login:** the user can toggle Start at login in the popover, or
  run `whyfy --enable-login` / `whyfy --disable-login` (use `/usr/bin/whyfy` for
  the `.deb` and `~/.local/bin/whyfy` for the tarball if needed). On Linux this
  writes `~/.config/autostart/whyfy.desktop`; on Windows it writes the `Whyfy`
  value under `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.
- **Wi-Fi password prompts:** if the desktop asks for a saved Wi-Fi password,
  the user enters it. Whyfy only joins connections already saved in the system.

## 5. Verify the installation

Verify without touching Wi-Fi. Do not run `--scan` for this check; it prints
nearby network names and asks the app to scan.

### Version command

The installed version must match the latest version resolved during install.
Expected output is one line, `whyfy <version> (Blood)` (for example
`whyfy 1.1.1 (Blood)`), with exit status `0`. Any other output or non-zero exit
status is a failure: stop and report it.

- macOS:

  ```sh
  whyfy --version
  ```
  If Homebrew's bin directory is not on `PATH`, run
  `/Applications/Whyfy.app/Contents/MacOS/whyfy --version`.

- Linux `.deb`:

  ```sh
  /usr/bin/whyfy --version
  ```

- Linux `.tar.gz`:

  ```sh
  ~/.local/bin/whyfy --version
  ```

- Windows PowerShell:

  ```powershell
  & "$env:LOCALAPPDATA\Programs\Whyfy\whyfy.exe" --version
  "exit: $LASTEXITCODE"
  ```

  Expected output is `whyfy <version> (Blood)` and `exit: 0`. The user may need
  to approve the SmartScreen warning before the command runs; never bypass it.

### Status command

`--status` reads the status file written by the running app. Start Whyfy (or ask
the user to start it) before checking. Do not include `ssid:` or `bssid:` lines
from its output in your report.

- macOS: `whyfy --status` (or the full app-binary path above).
- Linux `.deb`: `/usr/bin/whyfy --status`.
- Linux `.tar.gz`: `~/.local/bin/whyfy --status`.
- Windows PowerShell:
  `& "$env:LOCALAPPDATA\Programs\Whyfy\whyfy.exe" --status`.

When the app is running, exit status is `0`. A working status starts with
`permission: authorized` and includes `power: ...` and `auto switch: ...`.
Missing Location permission on macOS or Windows shows `permission: denied` or
`permission: restricted` (macOS can also show `not determined` before the
prompt; Linux and Windows can briefly show `starting`; Linux normally shows
`authorized` because it has no OS Location gate) together with
`not connected (location permission <label>)`, for example
`not connected (location permission denied)`. Exit status is still `0`; the user
must grant permission as described in section 4.

If Whyfy is not running, `--status` exits `1` and prints
`Whyfy is not running (no status file). Start Whyfy.app first.` on macOS, or
`Whyfy is not running (no status file). Start Whyfy first.` on Linux and Windows.
Start the app and retry; the status file is removed on Quit and can be stale if
the app was killed.

## 6. Upgrade, uninstall and troubleshooting

### Upgrade

- **macOS:** `brew update && brew upgrade --cask whyfy`, then check
  `whyfy --version`.
- **Linux `.deb`:** quit Whyfy, run the Linux Debian/Ubuntu block from section 2
  again (it resolves the latest version and verifies the checksum), then check
  `/usr/bin/whyfy --version`.
- **Linux `.tar.gz`:** quit Whyfy, run the Linux `.tar.gz` block from section 2
  again, then check `~/.local/bin/whyfy --version`.
- **Windows:** quit Whyfy, run the Windows block from section 2 again to replace
  the files in `%LOCALAPPDATA%\Programs\Whyfy`; if you use a different folder,
  turn Start at login off and on again. Config and logs stay in `%APPDATA%\Whyfy`
  and `%LOCALAPPDATA%\Whyfy`.

### Uninstall and what stays behind

- **macOS:** `brew uninstall --cask whyfy` removes `/Applications/Whyfy.app` and
  the `whyfy` command link. It leaves your config `~/.whyfy.json`, logs
  `~/Library/Logs/Whyfy` and application support
  `~/Library/Application Support/Whyfy`. `brew uninstall --zap --cask whyfy`
  also removes those and the app preferences/saved state listed in the cask's
  `zap` stanza.
- **Linux `.deb`:** `sudo apt remove whyfy` removes the package files. It leaves
  `~/.config/whyfy` (config), `~/.local/state/whyfy` (logs/state), and, if Start
  at login was on, `~/.config/autostart/whyfy.desktop`; turn Start at login off
  before removing or delete that file. The autostart entry is skipped while
  `/usr/bin/whyfy` is missing and works again after a reinstall.
- **Linux `.tar.gz`:** quit Whyfy, download and extract the same version again,
  verify its `.sha256`, then run `./uninstall.sh` from the extracted archive. It
  removes the installed files and the autostart entry and keeps
  `~/.config/whyfy` and `~/.local/state/whyfy`. Both scripts refuse to run as
  root.
- **Windows:** open the popover, turn Start at login off, click Quit, and delete
  the folder `%LOCALAPPDATA%\Programs\Whyfy`. Optionally delete `%APPDATA%\Whyfy`
  (config) and `%LOCALAPPDATA%\Whyfy` (logs/state). There is no installer or
  uninstall entry in Windows Settings. If you deleted the app without turning
  Start at login off, remove the `Whyfy` value under
  `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

### Troubleshooting

| What you see | Next action |
|---|---|
| `SHA-256 verification failed` or a Homebrew checksum mismatch | Stop. Delete the download and get it again from GitHub Releases; never install an unverified file. |
| `Whyfy is not running (no status file)...` (exit 1) | Start Whyfy (or ask the user to start it), wait a moment, and run `--status` again. |
| `--status` shows `permission: denied` / `restricted` / `not determined`, or `not connected (location permission ...)` | Ask the user to grant Location permission as in section 4, then rerun `--status`. |
| Popover shows **Location access is off** / **Location access is needed** or **Open Location Settings…** | User enables Location access for Whyfy in system settings. Do not try to change permissions yourself. |
| `Scan failed: location permission is not granted` | The Location permission is missing; ask the user to grant it. |
| `Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`, or UI shows **Wi-Fi unavailable** | Check that a Wi-Fi adapter is enabled and NetworkManager (Linux) or the WLAN AutoConfig service (Windows) is running. Whyfy picks the radio up again on its own. **Wi-Fi is off** means the radio is present but switched off; Whyfy never turns Wi-Fi on or off. |
| `Whyfy did not answer within 20 seconds. Is the app running?` | Start Whyfy, or wait and retry `--scan`; a failed Linux join can take about 15 seconds. |
| `VCRUNTIME140.dll was not found` | User installs the Microsoft Visual C++ Redistributable (x64) from <https://aka.ms/vc14/vc_redist.x64.exe> and starts `whyfy.exe` again. |
| Windows SmartScreen says "Windows protected your PC" | User clicks **More info**, then **Run anyway**. Never disable SmartScreen or add an exclusion. |
| Linux tarball says `whyfy-install: the bundled whyfy binary cannot run on this system.` | Unsupported or missing glibc/GLib/GTK/NetworkManager dependency. Stop and tell the user; use a supported Ubuntu/Debian `.deb` or Fedora tar.gz system. |
| Linux tarball says `whyfy-install: refusing to run as root` | Run the script again as the normal user without `sudo`. |
| GNOME shows no tray icon | User installs or enables the AppIndicator extension. If no tray host is available, the popover opens as a normal window. |

## 7. Status and limits

- **macOS:** stable; tested on real hardware.
- **Linux:** newer platform; tested with simulated Wi-Fi and NetworkManager in a
  virtual display, not on real Wi-Fi hardware or in a real desktop session.
- **Windows:** experimental; tested with simulated Wi-Fi only on build machines
  with no Wi-Fi adapter, not on a real Wi-Fi PC. The build is unsigned.

## 8. Report back to the user

Finish with a short report:

- the installed Whyfy version and OS/architecture, and which install path was
  used;
- that the SHA-256 or Homebrew checksum check passed (or the failure and where
  you stopped);
- the exact verification commands and results: `--version` output and exit
  status, and the permission/power/auto-switch status without SSIDs or BSSIDs;
- what the user still has to do: Location access (macOS/Windows), the GNOME
  AppIndicator extension if needed, the Visual C++ runtime if missing, and
  SmartScreen approval on Windows if it appeared;
- the honest platform status from section 7.
