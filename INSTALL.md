# Installing Whyfy

Instructions for an AI coding agent installing Whyfy for its user. A person can
follow them too. Work through the sections in order.

- Ask the user before `sudo`, trusting a Homebrew tap, clearing a quarantine
  flag, or accepting an unsigned-app warning (section 3).
- Never disable Gatekeeper, SmartScreen, Windows Defender or any other security
  protection system-wide.
- Never toggle, disconnect or join Wi-Fi to test Whyfy. Never print Wi-Fi
  network names (SSIDs) or BSSIDs in your report: `--status` output contains
  them.
- Stop and tell the user if a check fails or the system is unsupported.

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

## 2. Check for an existing Whyfy installation

Run the block for the user's OS. If it finds Whyfy, record the path and version
and go to **Upgrade** in section 7 instead of installing another copy. Do not
uninstall or overwrite it first.

### macOS

```sh
for app in /Applications/Whyfy.app "$HOME/Applications/Whyfy.app"; do
    if [ -d "$app" ]; then
        v="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$app/Contents/Info.plist" 2>/dev/null || echo unknown)"
        echo "found: $app version=$v"
    fi
done
if command -v brew >/dev/null 2>&1 && brew list --cask --versions whyfy 2>/dev/null; then
    echo "managed by Homebrew"
fi
```

This finds a manually installed or curl-installed `Whyfy.app` too, not only a
Homebrew cask.

### Linux

```sh
found=0
for bin in /usr/bin/whyfy "$HOME/.local/bin/whyfy"; do
    if [ -x "$bin" ]; then
        found=1
        echo "found: $bin $("$bin" --version 2>&1)"
    fi
done
if command -v dpkg-query >/dev/null 2>&1; then
    dpkg-query -W -f='package: whyfy ${Status} ${Version}\n' whyfy 2>/dev/null || true
fi
[ "$found" -eq 1 ] || echo "no existing Whyfy found"
```

If both `/usr/bin/whyfy` and `~/.local/bin/whyfy` exist, tell the user and ask
which one to keep.

### Windows

```powershell
$candidates = @()
if (Get-Command whyfy.exe -ErrorAction SilentlyContinue) { $candidates += (Get-Command whyfy.exe).Source }
foreach ($root in @((Join-Path $env:LOCALAPPDATA 'Programs'), (Join-Path $env:USERPROFILE 'Downloads'), (Join-Path $env:USERPROFILE 'Desktop'), (Join-Path $env:USERPROFILE 'Documents'))) {
    if (Test-Path -LiteralPath $root) {
        Get-ChildItem -LiteralPath $root -Filter whyfy.exe -File -Recurse -Depth 4 -ErrorAction SilentlyContinue | ForEach-Object { $candidates += $_.FullName }
    }
}
Get-Process whyfy -ErrorAction SilentlyContinue | ForEach-Object {
    try { if ($_.Path) { $candidates += $_.Path } } catch {}
}
$run = Get-ItemProperty -Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name Whyfy -ErrorAction SilentlyContinue
if ($run -and $run.Whyfy) { $candidates += ("$($run.Whyfy)" -replace '^"([^"]+)".*$', '$1') }
foreach ($exe in ($candidates | Where-Object { $_ } | Select-Object -Unique)) {
    if (Test-Path -LiteralPath $exe) {
        $v = (Get-Item -LiteralPath $exe).VersionInfo.FileVersion
        "found: $exe version=$v"
    }
}
```

## 3. Ask the user first

Do not run or approve these steps silently. Tell the user plainly what each one
does and get their agreement.

- **Linux `.deb`:** ask permission to use `sudo` and install Whyfy system-wide
  with `apt-get`. Never pipe a password or bypass `sudo`; if the user must type
  the password, let them run the command or approve it.
- **macOS Homebrew:** Whyfy is signed with a local certificate but is **not
  notarized or signed by Apple**. `brew trust inuoshios/tap` trusts the
  third-party tap's code, and the cask clears the quarantine flag on
  `/Applications/Whyfy.app`. Never disable Gatekeeper, never use
  `spctl --master-disable`, and never clear quarantine on other apps.
- **macOS curl installer:** for an existing Whyfy not managed by Homebrew, the
  installer verifies SHA-256, replaces the app, clears its quarantine flag and
  opens it. The same notarization warning applies; do not disable Gatekeeper.
- **Windows:** Whyfy is **not code-signed** (not signed by Microsoft or any
  publisher). Microsoft Defender SmartScreen may show "Windows protected your
  PC"; the user clicks **More info**, then **Run anyway**. A browser may warn
  that the file is not commonly downloaded; keep it only from this project's
  GitHub Releases. Never disable SmartScreen or Windows Defender, never add an
  exclusion, and never remove the Mark-of-the-Web or change security registry
  settings.

## 4. Install (recommended path per system)

### macOS: Homebrew cask

**Ask the user first:** approve trusting `inuoshios/tap` and clearing quarantine (section 3).

```sh
set -eu
command -v brew >/dev/null 2>&1 || { echo "Homebrew is not installed; stop and tell the user." >&2; exit 1; }
if brew commands 2>/dev/null | grep -qx trust; then
    brew trust inuoshios/tap
fi
brew install --cask inuoshios/tap/whyfy
```

`brew trust` exists only in Homebrew 6.0.0 and newer (tap trust was introduced
on 11 June 2026; see <https://docs.brew.sh/Tap-Trust>). On older Homebrew the
command does not exist and no tap trust is required: skip it and run the
fully-qualified `brew install --cask inuoshios/tap/whyfy` directly.

`brew install --cask` resolves the latest cask, verifies the DMG against the
cask's `sha256` before installing, stops on a mismatch, writes
`/Applications/Whyfy.app`, links `whyfy` into Homebrew's bin directory (usually
`/opt/homebrew/bin/whyfy`) to `/Applications/Whyfy.app/Contents/MacOS/whyfy`,
and runs the cask's postflight quarantine removal on `/Applications/Whyfy.app`.
Configuration (`~/.whyfy.json`), logs (`~/Library/Logs/Whyfy`) and support files
(`~/Library/Application Support/Whyfy`) are not created by the install.

### Linux Debian/Ubuntu: `.deb`

**Ask the user first:** approve `sudo` system-wide install (section 3).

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
`config.example.json`, `changelog.gz`). `apt-get` installs missing dependencies.

### Other supported Linux (including Fedora): `.tar.gz`

**Ask the user first:** confirm installing under `~/.local`; no `sudo` is needed.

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
`~/.local/share/whyfy/config.example.json`. `install.sh` refuses root and checks
that the bundled binary runs before installing. The temporary folder is removed
afterwards; to uninstall later, download and extract the same version again to
get `uninstall.sh`.

### Windows: `.zip`

**Ask the user first:** approve the unsigned app and SmartScreen step (section 3).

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

## 5. Start Whyfy and what only the user can do

After a first install, the agent may start Whyfy itself. The user must grant
Location permission when asked (and approve SmartScreen or a login item if
prompted). Do not change permissions or security settings for them.

- **macOS:** start with `open /Applications/Whyfy.app` (or the path found in
  section 2). The user clicks **Allow** when macOS asks for Location access. If
  denied, the popover has an **Open Location Settings…** button; the user
  enables Whyfy under **System Settings → Privacy & Security → Location
  Services**. If macOS says the login item needs approval, the user approves
  Whyfy under **System Settings → General → Login Items**.
- **Windows:** start with
  `Start-Process "$env:LOCALAPPDATA\Programs\Whyfy\whyfy.exe"`. The user clicks
  **More info → Run anyway** if SmartScreen appears, and allows Location access
  when Windows 11 24H2+ asks or when the popover shows its Location button. If
  `VCRUNTIME140.dll was not found`, the user installs the free Microsoft Visual
  C++ Redistributable (x64) from
  <https://aka.ms/vc14/vc_redist.x64.exe> (not included in the zip).
- **Linux:** start `/usr/bin/whyfy`, `~/.local/bin/whyfy`, or the application
  menu entry. On GNOME the tray needs the AppIndicator extension (Ubuntu
  includes it); the user installs or enables it if needed. If no tray host is
  available, the popover opens as a normal window. The user enters any saved
  Wi-Fi password the desktop asks for.
- **Start at login:** the user toggles Start at login in the popover, or runs
  `whyfy --enable-login` / `whyfy --disable-login` (full paths
  `/usr/bin/whyfy` for the `.deb`, `~/.local/bin/whyfy` for the tarball). Linux
  writes `~/.config/autostart/whyfy.desktop`; Windows writes the `Whyfy` value
  under `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

## 6. Verify the installation

Verify without touching Wi-Fi. Do not run `--scan` for this check; it prints
nearby network names and asks the app to scan. Do not include `ssid:` or
`bssid:` lines from `--status` in your report.

### Version command

The reported version must equal the latest version resolved during install.
Expected output is `whyfy <version> (Blood)` (for example
`whyfy 1.1.1 (Blood)`) with exit status `0`. Any other output or non-zero exit
status is a failure.

- macOS: `whyfy --version`, or
  `/Applications/Whyfy.app/Contents/MacOS/whyfy --version` if `whyfy` is not on
  `PATH`.
- Linux `.deb`: `/usr/bin/whyfy --version`.
- Linux `.tar.gz`: `~/.local/bin/whyfy --version`.
- Windows PowerShell: `whyfy.exe` is a GUI-subsystem program, so
  `& path\to\whyfy.exe --version` does not wait reliably and `$LASTEXITCODE`
  may be stale or empty. Use this helper (works in Windows PowerShell 5.1 and
  PowerShell 7) for `--version` and `--status`:

  ```powershell
  function Invoke-WhyfyCli {
      param([string]$Exe, [string]$Arguments)
      $psi = New-Object System.Diagnostics.ProcessStartInfo
      $psi.FileName = $Exe
      $psi.Arguments = $Arguments
      $psi.UseShellExecute = $false
      $psi.RedirectStandardOutput = $true
      $psi.RedirectStandardError = $true
      $psi.CreateNoWindow = $true
      $p = [System.Diagnostics.Process]::Start($psi)
      $outTask = $p.StandardOutput.ReadToEndAsync()
      $errTask = $p.StandardError.ReadToEndAsync()
      if (-not $p.WaitForExit(30000)) {
          try { $p.Kill() } catch {}
          throw "whyfy $Arguments timed out"
      }
      $out = $outTask.GetAwaiter().GetResult()
      $err = $errTask.GetAwaiter().GetResult()
      $code = $p.ExitCode
      $p.Dispose()
      [pscustomobject]@{ Out = $out.Trim(); Err = $err.Trim(); ExitCode = $code }
  }

  $r = Invoke-WhyfyCli "$env:LOCALAPPDATA\Programs\Whyfy\whyfy.exe" '--version'
  $r.Out
  "exit: $($r.ExitCode)"
  ```

  Expected output is `whyfy <version> (Blood)` and `exit: 0`; `$r.Err` should be
  empty. The user may need to approve SmartScreen before the first run.

### Status command

`--status` reads the status file written by the running app; start Whyfy (or
ask the user) first. When the app is running, exit status is `0` and the output
starts with `permission: authorized` and includes `power: ...` and
`auto switch: ...`. Missing Location permission on macOS or Windows shows
`permission: denied` or `permission: restricted` (macOS can also show
`not determined` before the prompt; Linux and Windows can briefly show
`starting`; Linux normally shows `authorized` because it has no OS Location
gate) and `not connected (location permission <label>)`, for example
`not connected (location permission denied)`. Exit status is still `0`; the user
must grant permission as in section 5. If Whyfy is not running, `--status` exits
`1` and prints `Whyfy is not running (no status file). Start Whyfy.app first.`
on macOS or `Whyfy is not running (no status file). Start Whyfy first.` on Linux
and Windows.

- macOS: `whyfy --status` (or the full app-binary path).
- Linux `.deb`: `/usr/bin/whyfy --status`.
- Linux `.tar.gz`: `~/.local/bin/whyfy --status`.
- Windows PowerShell: using `Invoke-WhyfyCli` from above:

  ```powershell
  $r = Invoke-WhyfyCli "$env:LOCALAPPDATA\Programs\Whyfy\whyfy.exe" '--status'
  $r.Out
  "exit: $($r.ExitCode)"
  ```

The status file is removed on Quit and can be stale if the app was killed.

## 7. Upgrade, uninstall and troubleshooting

### Upgrade

Quit the running old version first; otherwise it can keep running the old
binary after the files are upgraded. Compare the existing version from section
2 with the latest version; if already current, skip to verification. Ask the
user for the same approvals as in section 3.

- **macOS (Homebrew cask):**

  ```sh
  pkill -f 'Whyfy.app/Contents/MacOS/whyfy' 2>/dev/null || true
  brew update && brew upgrade --cask whyfy
  open /Applications/Whyfy.app
  sleep 2
  pid="$(pgrep -f 'Whyfy.app/Contents/MacOS/whyfy' | head -n 1)"
  [ -n "$pid" ] || { echo "Whyfy did not start." >&2; exit 1; }
  ps -o pid=,lstart=,command= -p "$pid"
  ```

  Confirm the process `lstart` is after the upgrade and the path is the app
  binary (`Whyfy.app/Contents/MacOS/whyfy`); if not, quit and
  `open /Applications/Whyfy.app` again. Then check `whyfy --version`.

- **macOS (existing app not managed by Homebrew):** use the repository's curl
  installer, which verifies SHA-256, replaces the app, clears quarantine and
  opens it:

  ```sh
  curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
  ```

  Confirm with the same `pgrep`/`ps -o pid=,lstart=,command=` check above
  (or the path found in section 2), then check the app binary's `--version`.

- **Linux `.deb`:** quit with `pkill -x whyfy`, run the Linux `.deb` block from
  section 4 (with the `sudo` approval), start `/usr/bin/whyfy`, and confirm the
  process:

  ```sh
  pgrep -x whyfy >/dev/null || { echo "Whyfy is not running." >&2; exit 1; }
  ps -o pid=,lstart=,cmd= -p "$(pgrep -x whyfy | head -n 1)"
  ```

  The start time must be after the upgrade and the command must be
  `/usr/bin/whyfy`; then check `/usr/bin/whyfy --version`.

- **Linux `.tar.gz`:** quit with `pkill -x whyfy`, run the Linux `.tar.gz` block
  from section 4, start `~/.local/bin/whyfy`, and run the same `pgrep`/`ps`
  check. The command must be `~/.local/bin/whyfy`; then check
  `~/.local/bin/whyfy --version`.

- **Windows:** quit with `Stop-Process -Name whyfy -ErrorAction SilentlyContinue`
  (or Quit in the popover), run the Windows block from section 4, and start the
  new copy:

  ```powershell
  Start-Process "$env:LOCALAPPDATA\Programs\Whyfy\whyfy.exe"
  Start-Sleep -Seconds 2
  Get-Process whyfy -ErrorAction SilentlyContinue | Select-Object Id, StartTime, Path
  ```

  Confirm `StartTime` is after the upgrade and `Path` is
  `%LOCALAPPDATA%\Programs\Whyfy\whyfy.exe`. If the old copy was in another
  folder, remove that old folder after confirming with the user and turn Start
  at login off and on again. Then check `--version` with `Invoke-WhyfyCli` from
  section 6.

### Uninstall and what stays behind

- **macOS:** `brew uninstall --cask whyfy` removes `/Applications/Whyfy.app` and
  the `whyfy` command link. It leaves config `~/.whyfy.json`, logs
  `~/Library/Logs/Whyfy` and application support
  `~/Library/Application Support/Whyfy`. `brew uninstall --zap --cask whyfy`
  also removes those and the app preferences/saved state listed in the cask's
  `zap` stanza. For a curl-installed copy, delete `Whyfy.app` and the `whyfy`
  command link.
- **Linux `.deb`:** `sudo apt remove whyfy` removes the package files and leaves
  `~/.config/whyfy` (config), `~/.local/state/whyfy` (logs/state), and
  `~/.config/autostart/whyfy.desktop` if Start at login was on; turn it off
  before removing or delete that file. The autostart entry is skipped while
  `/usr/bin/whyfy` is missing and works again after a reinstall.
- **Linux `.tar.gz`:** quit Whyfy, download and extract the same version again,
  verify its `.sha256`, then run `./uninstall.sh` from the extracted archive. It
  removes the installed files and the autostart entry and keeps
  `~/.config/whyfy` and `~/.local/state/whyfy`. Both scripts refuse root.
- **Windows:** turn Start at login off in the popover, click Quit, and delete
  the folder `%LOCALAPPDATA%\Programs\Whyfy`. Optionally delete `%APPDATA%\Whyfy`
  (config) and `%LOCALAPPDATA%\Whyfy` (logs/state). There is no installer or
  uninstall entry in Windows Settings. If the app was deleted without turning
  Start at login off, remove the `Whyfy` value under
  `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

### Troubleshooting

| What you see | Next action |
|---|---|
| `SHA-256 verification failed` or a Homebrew checksum mismatch | Stop. Delete the download and get it again from GitHub Releases; never install an unverified file. |
| `Whyfy is not running (no status file)...` (exit 1) | Start Whyfy (section 5) and rerun `--status`. |
| `--status` permission is not `authorized`, or `Scan failed: location permission is not granted` | Grant Location permission as in section 5. |
| `Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`, or UI shows **Wi-Fi unavailable** | Check that a Wi-Fi adapter is enabled and NetworkManager (Linux) or WLAN AutoConfig (Windows) is running. Whyfy recovers on its own. **Wi-Fi is off** means the radio is present but switched off; Whyfy never turns Wi-Fi on or off. |
| `Whyfy did not answer within 20 seconds. Is the app running?` | Start Whyfy, or wait and retry `--scan`; a failed Linux join can take about 15 seconds. |
| `VCRUNTIME140.dll was not found` | The user installs the Visual C++ runtime from section 5. |
| Linux tarball says `whyfy-install: the bundled whyfy binary cannot run on this system.` | Unsupported or missing glibc/GLib/GTK/NetworkManager dependency. Stop; use a supported Ubuntu/Debian `.deb` or Fedora `.tar.gz` system. |
| Linux tarball says `whyfy-install: refusing to run as root` | Run it again as the normal user without `sudo`. |
| GNOME shows no tray icon | Enable the AppIndicator extension (section 5). |

## 8. Status and limits

- **macOS:** stable; tested on real hardware.
- **Linux:** newer platform; tested with simulated Wi-Fi and NetworkManager in a
  virtual display, not on real Wi-Fi hardware or in a real desktop session.
- **Windows:** experimental; tested with simulated Wi-Fi only on build machines
  with no Wi-Fi adapter, not on a real Wi-Fi PC. The build is unsigned.

## 9. Report back to the user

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
- the honest platform status from section 8.
