param(
    [string]$Exe = 'build/whyfy.exe',
    [int]$SoakSeconds = 180
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exePath = (Resolve-Path -LiteralPath (Join-Path $repo $Exe)).Path
$runRoot = Join-Path $repo 'build\win-app-run'
if (Test-Path -LiteralPath $runRoot) { Remove-Item -LiteralPath $runRoot -Recurse -Force }
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
$appdata = Join-Path $runRoot 'appdata'
$localappdata = Join-Path $runRoot 'localappdata'
New-Item -ItemType Directory -Force -Path $appdata | Out-Null
New-Item -ItemType Directory -Force -Path $localappdata | Out-Null
$statusPath = Join-Path $localappdata 'Whyfy\status.txt'
$logPath = Join-Path $localappdata 'Whyfy\Logs\whyfy.log'
$reportPath = Join-Path $runRoot 'report.txt'

$script:checks = 0
$script:failures = 0
$script:reportLines = New-Object 'System.Collections.Generic.List[string]'

function Add-ReportLine([string]$Line) {
    $script:reportLines.Add($Line)
    Write-Host $Line
}

function Check([bool]$Condition, [string]$Message) {
    $script:checks++
    if (-not $Condition) { $script:failures++ }
    Add-ReportLine ("{0} {1}" -f ($(if ($Condition) { 'PASS' } else { 'FAIL' })), $Message)
}

function Write-Report {
    $summary = "RESULT {0} checks={1} failures={2}" -f ($(if ($script:failures -eq 0) { 'PASS' } else { 'FAIL' })), $script:checks, $script:failures
    Add-ReportLine $summary
    [System.IO.File]::WriteAllLines($reportPath, $script:reportLines, [System.Text.UTF8Encoding]::new($false))
}

Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class WhyfyWin {
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lp);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder sb, int cap);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)]
    public struct NOTIFYICONIDENTIFIER {
        public uint cbSize;
        public IntPtr hWnd;
        public uint uID;
        public Guid guidItem;
    }
    [DllImport("shell32.dll")]
    public static extern int Shell_NotifyIconGetRect(ref NOTIFYICONIDENTIFIER id, out RECT rect);

    public static IntPtr FindWindowForPid(int pid, string cls) {
        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate(IntPtr h, IntPtr lp) {
            uint wpid = 0;
            GetWindowThreadProcessId(h, out wpid);
            if ((int)wpid != pid) return true;
            StringBuilder sb = new StringBuilder(128);
            GetClassNameW(h, sb, sb.Capacity);
            if (sb.ToString() == cls) { found = h; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static int CountWindows(string cls, int pidOrZero) {
        int count = 0;
        EnumWindows(delegate(IntPtr h, IntPtr lp) {
            uint wpid = 0;
            GetWindowThreadProcessId(h, out wpid);
            if (pidOrZero != 0 && (int)wpid != pidOrZero) return true;
            StringBuilder sb = new StringBuilder(128);
            GetClassNameW(h, sb, sb.Capacity);
            if (sb.ToString() == cls) count++;
            return true;
        }, IntPtr.Zero);
        return count;
    }

    public static bool TrayIconRegistered(IntPtr hwnd) {
        NOTIFYICONIDENTIFIER id = new NOTIFYICONIDENTIFIER();
        id.cbSize = (uint)Marshal.SizeOf(typeof(NOTIFYICONIDENTIFIER));
        id.hWnd = hwnd;
        id.uID = 1;
        RECT r;
        int hr = Shell_NotifyIconGetRect(ref id, out r);
        return hr == 0;
    }

    public static void TrayClick(IntPtr hwnd) {
        // WM_APP + 1 with MAKELPARAM(NIN_SELECT (WM_USER + 0), uID = 1)
        uint lparam = (uint)((1 << 16) | (0x0400 & 0xFFFF));
        PostMessageW(hwnd, 0x8001u, IntPtr.Zero, (IntPtr)lparam);
    }

    public static void PostKey(IntPtr hwnd, int vk) {
        PostMessageW(hwnd, 0x0100u, (IntPtr)vk, IntPtr.Zero);
    }

    public static void ClosePopover(IntPtr hwnd) {
        PostMessageW(hwnd, 0x0010u, IntPtr.Zero, IntPtr.Zero);
    }
}
'@

function Invoke-ProcessCapture {
    param(
        [string]$FilePath,
        [string[]]$Arguments,
        [hashtable]$Environment = @{},
        [int]$TimeoutMs = 30000
    )
    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $FilePath
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    foreach ($a in $Arguments) { $psi.ArgumentList.Add($a) }
    foreach ($k in $Environment.Keys) { $psi.Environment[$k] = [string]$Environment[$k] }
    $p = [System.Diagnostics.Process]::Start($psi)
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit($TimeoutMs)) {
        try { $p.Kill($true) } catch {}
        throw "process $FilePath $($Arguments -join ' ') timed out after ${TimeoutMs}ms"
    }
    $outText = $outTask.GetAwaiter().GetResult()
    $errText = $errTask.GetAwaiter().GetResult()
    $code = $p.ExitCode
    $p.Dispose()
    return [pscustomobject]@{ ExitCode = $code; Out = $outText; Err = $errText }
}

function Read-TextIfExists([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return '' }
    try {
        $t = Get-Content -Raw -LiteralPath $Path
        if ($null -eq $t) { return '' }
        return [string]$t
    } catch {
        return ''
    }
}

function Wait-Until {
    param([scriptblock]$Condition, [int]$TimeoutMs, [int]$StepMs = 50)
    $deadline = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
    while ([DateTime]::UtcNow -lt $deadline) {
        if (& $Condition) { return $true }
        Start-Sleep -Milliseconds $StepMs
    }
    return (& $Condition)
}

function Is-ProcessAlive([System.Diagnostics.Process]$p) {
    try { $p.Refresh(); return -not $p.HasExited } catch { return $false }
}

$isolatedEnv = @{
    APPDATA = $appdata
    LOCALAPPDATA = $localappdata
}

# Shared .blood wording expected on a computer with no Wi-Fi adapter.
# The shared wording change ("Wi-Fi unavailable" instead of "Wi-Fi is off")
# only needs these strings updated; every no-adapter check below reads them.
$NoAdapterPermissionLine = 'permission: authorized'
$NoAdapterPowerLine = 'power: unavailable'
$NoAdapterStatusLine = 'not connected (Wi-Fi unavailable)'
$NoAdapterScanMessage = 'Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running'
$NoAdapterLogLine = 'Wi-Fi unavailable'

function Invoke-CliFromCmd([string]$Arguments, [string]$OutFile) {
    $batch = Join-Path $runRoot 'cli_cmd.cmd'
    $codeFile = Join-Path $runRoot 'cli_cmd.code'
    if (Test-Path -LiteralPath $OutFile) { Remove-Item -LiteralPath $OutFile -Force }
    if (Test-Path -LiteralPath $codeFile) { Remove-Item -LiteralPath $codeFile -Force }
    $content = "@echo off`r`n`"$exePath`" $Arguments`r`nset RC=%ERRORLEVEL%`r`n> `"$codeFile`" echo %RC%`r`nexit /b %RC%`r`n"
    [System.IO.File]::WriteAllText($batch, $content, [System.Text.ASCIIEncoding]::new())
    $probe = Join-Path $PSScriptRoot 'cmd_console_probe.ps1'
    $shellPath = [Environment]::ProcessPath
    if (-not $shellPath) { $shellPath = (Get-Process -Id $PID).Path }
    $r = Invoke-ProcessCapture $shellPath @('-NoProfile', '-NonInteractive', '-File', $probe, '-Batch', $batch, '-OutFile', $OutFile) $isolatedEnv 45000
    if ($r.ExitCode -ne 0) {
        throw "cmd console probe failed: $($r.Err) $($r.Out)"
    }
    $outText = Read-TextIfExists $OutFile
    $codeText = (Read-TextIfExists $codeFile).Trim()
    $code = -1
    if ($codeText -match '^-?[0-9]+$') { $code = [int]$codeText }
    return [pscustomobject]@{ ExitCode = $code; Out = $outText; Err = $r.Err }
}

function Invoke-CliDirect([string]$Arguments) {
    $argsList = $Arguments.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries)
    return Invoke-ProcessCapture $exePath $argsList $isolatedEnv 30000
}

function Invoke-CliPipe([string]$Arguments) {
    $oldApp = $env:APPDATA
    $oldLocal = $env:LOCALAPPDATA
    try {
        $env:APPDATA = $appdata
        $env:LOCALAPPDATA = $localappdata
        $argsList = $Arguments.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries)
        $outText = (& $exePath @argsList 2>&1 | ForEach-Object { "$_" }) -join "`n"
        $code = $LASTEXITCODE
        return [pscustomobject]@{ ExitCode = $code; Out = $outText; Err = '' }
    } finally {
        $env:APPDATA = $oldApp
        $env:LOCALAPPDATA = $oldLocal
    }
}

$runKeyPath = 'Software\Microsoft\Windows\CurrentVersion\Run'
$hadWhyfy = $false
$oldWhyfyValue = $null
$oldWhyfyKind = [Microsoft.Win32.RegistryValueKind]::String
$runKey = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($runKeyPath, $false)
if ($null -ne $runKey) {
    try {
        if (@($runKey.GetValueNames()) -contains 'Whyfy') {
            $hadWhyfy = $true
            $oldWhyfyValue = $runKey.GetValue('Whyfy', $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            $oldWhyfyKind = $runKey.GetValueKind('Whyfy')
        }
    } finally { $runKey.Close() }
} elseif ($hadWhyfy) {
    throw "could not open HKCU\$runKeyPath"
}

function Remove-WhyfyRunValue {
    $k = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($runKeyPath, $true)
    if ($null -ne $k) {
        try { $k.DeleteValue('Whyfy', $false) } finally { $k.Close() }
    }
}

function Get-WhyfyRunValue {
    $k = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($runKeyPath, $false)
    if ($null -eq $k) { return [pscustomobject]@{ Exists = $false; Value = $null; Kind = $null } }
    try {
        if (@($k.GetValueNames()) -contains 'Whyfy') {
            return [pscustomobject]@{
                Exists = $true
                Value = $k.GetValue('Whyfy', $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
                Kind = $k.GetValueKind('Whyfy')
            }
        }
        return [pscustomobject]@{ Exists = $false; Value = $null; Kind = $null }
    } finally { $k.Close() }
}

function Test-NoConsole([int]$TargetPid) {
    $helper = Join-Path $runRoot 'console_check.ps1'
    $helperText = @'
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class ConCheck {
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool FreeConsole();
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool AttachConsole(uint pid);
    public static string Check(uint pid) {
        FreeConsole();
        if (AttachConsole(pid)) { return "HAS_CONSOLE"; }
        int err = Marshal.GetLastWin32Error();
        return err == 6 ? "NO_CONSOLE" : ("ERR_" + err);
    }
}
"@
[ConCheck]::Check([uint32]$args[0])
'@
    [System.IO.File]::WriteAllText($helper, $helperText, [System.Text.UTF8Encoding]::new($false))
    $shellPath = [Environment]::ProcessPath
    if (-not $shellPath) { $shellPath = (Get-Process -Id $PID).Path }
    $r = Invoke-ProcessCapture $shellPath @('-NoProfile', '-NonInteractive', '-File', $helper, "$TargetPid") @{} 15000
    return [pscustomobject]@{ Ok = ($r.Out.Trim() -eq 'NO_CONSOLE'); Detail = $r.Out.Trim() }
}

function Open-PopoverCost([IntPtr]$Hwnd) {
    [WhyfyWin]::TrayClick($Hwnd)
    return (Wait-Until { [WhyfyWin]::IsWindowVisible($Hwnd) } 3000 30)
}

function Send-Key([IntPtr]$Hwnd, [int]$Vk) {
    [WhyfyWin]::PostKey($Hwnd, $Vk)
    Start-Sleep -Milliseconds 140
}

function Toggle-LoginViaUi([IntPtr]$Hwnd) {
    if (-not [WhyfyWin]::IsWindowVisible($Hwnd)) {
        if (-not (Open-PopoverCost $Hwnd)) { throw 'popover did not open for login toggle' }
        Start-Sleep -Milliseconds 200
    }
    Send-Key $Hwnd 0x24 # VK_HOME -> Scan now
    Send-Key $Hwnd 0x28 # VK_DOWN -> Reconnect
    Send-Key $Hwnd 0x28 # VK_DOWN -> Auto switch
    Send-Key $Hwnd 0x28 # VK_DOWN -> Start at login
    Send-Key $Hwnd 0x0D # VK_RETURN
}

function Close-Popover([IntPtr]$Hwnd) {
    if ([WhyfyWin]::IsWindowVisible($Hwnd)) {
        [WhyfyWin]::ClosePopover($Hwnd)
        [void](Wait-Until { -not [WhyfyWin]::IsWindowVisible($Hwnd) } 2000 30)
    }
}

$proc = $null
try {
    if ($hadWhyfy) {
        Add-ReportLine 'NOTE: an existing HKCU Run\Whyfy value was saved and restored after this run.'
        Remove-WhyfyRunValue
    }

    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $exePath
    $psi.UseShellExecute = $false
    $psi.WorkingDirectory = $runRoot
    $psi.CreateNoWindow = $true
    $psi.Environment['APPDATA'] = $appdata
    $psi.Environment['LOCALAPPDATA'] = $localappdata
    $proc = [System.Diagnostics.Process]::Start($psi)
    Check ($null -ne $proc -and -not $proc.HasExited) 'release whyfy.exe starts with no arguments'

    $hwnd = [IntPtr]::Zero
    $script:foundHwnd = [IntPtr]::Zero
    $windowOk = Wait-Until {
        if ($proc.HasExited) { return $false }
        $script:foundHwnd = [WhyfyWin]::FindWindowForPid($proc.Id, 'WhyfyPopoverWindow')
        return ($script:foundHwnd -ne [IntPtr]::Zero)
    } 10000 50
    if ($script:foundHwnd) { $hwnd = $script:foundHwnd }
    Check ($windowOk -and $hwnd -ne [IntPtr]::Zero) 'popover window exists for the running process'
    Check ([WhyfyWin]::CountWindows('WhyfyPopoverWindow', 0) -eq 1) 'exactly one Whyfy popover window exists at startup'
    Check (-not [WhyfyWin]::IsWindowVisible($hwnd)) 'popover starts hidden'
    $trayOk = Wait-Until { [WhyfyWin]::TrayIconRegistered($hwnd) } 5000 100
    Check $trayOk 'release app notification-area icon is registered with Explorer'

    $console = Test-NoConsole $proc.Id
    Check $console.Ok ("release app has no console window ({0})" -f $console.Detail)

    # Honest state on a runner with no Wi-Fi adapter.
    $statusOk = Wait-Until {
        $t = Read-TextIfExists $statusPath
        return ($t.Contains($NoAdapterPermissionLine) -and $t.Contains($NoAdapterPowerLine) -and $t.Contains($NoAdapterStatusLine))
    } 10000 100
    $statusText = Read-TextIfExists $statusPath
    Check $statusOk 'status file appears in the isolated LOCALAPPDATA state dir'
    Check $statusText.Contains($NoAdapterPermissionLine) 'no-adapter state: permission is authorized (not falsely denied)'
    Check ($statusText -notmatch 'interface:' -and $statusText -notmatch 'ssid:') 'no-adapter state: no interface or SSID is invented'
    Check $statusText.Contains($NoAdapterPowerLine) ("no-adapter state: power says '{0}'" -f $NoAdapterPowerLine)
    Check $statusText.Contains($NoAdapterStatusLine) ("no-adapter state: status says '{0}'" -f $NoAdapterStatusLine)
    $logOk = Wait-Until {
        $t = Read-TextIfExists $logPath
        return ($t -match 'whyfy starting' -and $t.Contains($NoAdapterLogLine))
    } 10000 100
    $logText = Read-TextIfExists $logPath
    Check $logOk ("log file is written with startup and '{0}' lines" -f $NoAdapterLogLine)
    $stampOk = ($logText -match '(?m)^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} ')
    Check $stampOk 'log lines start with YYYY-MM-DD HH:mm:ss timestamps'

    # --status and --scan against the running app from cmd, PowerShell and a pipe.
    $cmdStatus = Invoke-CliFromCmd '--status' (Join-Path $runRoot 'status_cmd.txt')
    $cmdStatusOut = (("" + $cmdStatus.Out).Trim() -replace "`r?`n", ' | ')
    $cmdStatusErr = (("" + $cmdStatus.Err).Trim() -replace "`r?`n", ' | ')
    Add-ReportLine ("NOTE: cmd --status exit={0} out='{1}' err='{2}'" -f $cmdStatus.ExitCode, $cmdStatusOut, $cmdStatusErr)
    Check ($cmdStatus.ExitCode -eq 0 -and $cmdStatus.Out.Contains($NoAdapterPowerLine) -and $cmdStatus.Out.Contains($NoAdapterStatusLine)) '--status from cmd reports the running app state and an unavailable radio'
    $psStatus = Invoke-CliDirect '--status'
    Check ($psStatus.ExitCode -eq 0 -and $psStatus.Out.Contains($NoAdapterPowerLine) -and $psStatus.Out.Contains($NoAdapterStatusLine)) '--status from PowerShell reports the running app state and an unavailable radio'
    $pipeStatus = Invoke-CliPipe '--status'
    Check ($pipeStatus.ExitCode -eq 0 -and $pipeStatus.Out.Contains($NoAdapterPowerLine) -and $pipeStatus.Out.Contains($NoAdapterStatusLine)) '--status through a pipe reports the running app state and an unavailable radio'

    $cmdScan = Invoke-CliFromCmd '--scan' (Join-Path $runRoot 'scan_cmd.txt')
    $cmdScanOut = (("" + $cmdScan.Out).Trim() -replace "`r?`n", ' | ')
    $cmdScanErr = (("" + $cmdScan.Err).Trim() -replace "`r?`n", ' | ')
    Add-ReportLine ("NOTE: cmd --scan exit={0} out='{1}' err='{2}'" -f $cmdScan.ExitCode, $cmdScanOut, $cmdScanErr)
    Check ($cmdScan.ExitCode -ne 0 -and $cmdScan.Out.Contains($NoAdapterScanMessage)) '--scan from cmd against the running no-adapter app fails clearly without inventing networks'
    $psScan = Invoke-CliDirect '--scan'
    Check ($psScan.ExitCode -ne 0 -and $psScan.Out.Contains($NoAdapterScanMessage)) '--scan from PowerShell against the running no-adapter app fails clearly'
    $pipeScan = Invoke-CliPipe '--scan'
    Check ($pipeScan.ExitCode -ne 0 -and $pipeScan.Out.Contains($NoAdapterScanMessage)) '--scan through a pipe against the running no-adapter app fails clearly'
    Add-ReportLine ("NOTE: no-adapter --scan message: {0}" -f $cmdScanOut)

    # Second start must exit quickly and not create a second window/icon.
    $secondTimedOut = $false
    $secondCode = -1
    try {
        $secondResult = Invoke-ProcessCapture $exePath @() $isolatedEnv 5000
        $secondCode = $secondResult.ExitCode
    } catch {
        $secondTimedOut = $true
    }
    Check ((-not $secondTimedOut) -and $secondCode -eq 0) ("second start exits promptly with code 0 (timedOut={0}, code={1})" -f $secondTimedOut, $secondCode)
    Check ([WhyfyWin]::CountWindows('WhyfyPopoverWindow', 0) -eq 1) 'second start created no second popover window'
    Check ((Is-ProcessAlive $proc) -and [WhyfyWin]::TrayIconRegistered($hwnd)) 'first instance and its tray icon remain after the second start'
    $logAfterSecond = Read-TextIfExists $logPath
    $startLines = ([regex]::Matches($logAfterSecond, 'whyfy starting')).Count
    Check ($startLines -eq 1) 'second start did not start another app loop or log a second startup'

    # Start at login through the real UI and the registry.
    $beforeRun = Get-WhyfyRunValue
    Check (-not $beforeRun.Exists) 'start at login registry value is absent before toggling'
    Toggle-LoginViaUi $hwnd
    $onOk = Wait-Until {
        $r = Get-WhyfyRunValue
        return ($r.Exists -and $r.Kind -eq [Microsoft.Win32.RegistryValueKind]::String -and
                $r.Value -ieq ('"' + $exePath + '"'))
    } 8000 100
    $onValue = Get-WhyfyRunValue
    Check $onOk ("UI Start at login on writes HKCU Run Whyfy = quoted exe path (got exists={0}, value='{1}', kind={2})" -f $onValue.Exists, $onValue.Value, $onValue.Kind)
    $onLogOk = Wait-Until { (Read-TextIfExists $logPath) -match 'start at login turned on' } 3000 100
    Check $onLogOk 'start at login on is logged'
    Send-Key $hwnd 0x1B # VK_ESCAPE closes popover
    [void](Wait-Until { -not [WhyfyWin]::IsWindowVisible($hwnd) } 2000 30)
    Toggle-LoginViaUi $hwnd
    $offOk = Wait-Until { -not (Get-WhyfyRunValue).Exists } 8000 100
    Check $offOk 'UI Start at login off removes HKCU Run Whyfy'
    $offLogOk = Wait-Until { (Read-TextIfExists $logPath) -match 'start at login turned off' } 3000 100
    Check $offLogOk 'start at login off is logged'
    Close-Popover $hwnd

    # Soak: handles and memory stay flat over a few minutes while the app idles
    # and its popover opens/closes.
    for ($i = 0; $i -lt 8; $i++) {
        [void](Open-PopoverCost $hwnd)
        Start-Sleep -Milliseconds 120
        Close-Popover $hwnd
        Start-Sleep -Milliseconds 80
    }
    Start-Sleep -Milliseconds 1500
    $proc.Refresh()
    $baseHandles = $proc.HandleCount
    $basePrivate = $proc.PrivateMemorySize64
    $handles = @($baseHandles)
    $privates = @($basePrivate)
    $soakStart = [DateTime]::UtcNow
    $nextUi = 8
    $loggedAt = 0
    while (([DateTime]::UtcNow - $soakStart).TotalSeconds -lt $SoakSeconds) {
        Start-Sleep -Seconds 5
        if (-not (Is-ProcessAlive $proc)) { throw 'app exited during the memory/handle soak' }
        $elapsed = ([DateTime]::UtcNow - $soakStart).TotalSeconds
        if ($elapsed -ge $nextUi) {
            $nextUi += 12
            [void](Open-PopoverCost $hwnd)
            Start-Sleep -Milliseconds 120
            Close-Popover $hwnd
            Start-Sleep -Milliseconds 120
            $proc.Refresh()
        }
        $proc.Refresh()
        $handles += $proc.HandleCount
        $privates += $proc.PrivateMemorySize64
        if (([DateTime]::UtcNow - $soakStart).TotalSeconds - $loggedAt -ge 30) {
            $loggedAt = [int]([DateTime]::UtcNow - $soakStart).TotalSeconds
            Add-ReportLine ("soak t={0}s handles={1} private_mb={2:N1}" -f $loggedAt, $proc.HandleCount, ($proc.PrivateMemorySize64 / 1MB))
        }
    }
    $hMin = ($handles | Measure-Object -Minimum).Minimum
    $hMax = ($handles | Measure-Object -Maximum).Maximum
    $mMin = ($privates | Measure-Object -Minimum).Minimum
    $mMax = ($privates | Measure-Object -Maximum).Maximum
    $hEnd = $handles[-1]
    $mEnd = $privates[-1]
    $handleGrowth = $hMax - $hMin
    $memGrowth = ($mMax - $mMin) / 1MB
    $endHandleDelta = $hEnd - $baseHandles
    $endMemDeltaMb = ($mEnd - $basePrivate) / 1MB
    Add-ReportLine ("soak summary seconds={0} samples={1} handles base={2} min={3} max={4} end={5} private_mb base={6:N1} min={7:N1} max={8:N1} end={9:N1}" -f $SoakSeconds, $handles.Count, $baseHandles, $hMin, $hMax, $hEnd, ($basePrivate / 1MB), ($mMin / 1MB), ($mMax / 1MB), ($mEnd / 1MB))
    Check ($handleGrowth -le 4 -and $endHandleDelta -le 4) ("handles do not grow over {0}s soak (range {1}, end delta {2})" -f $SoakSeconds, $handleGrowth, $endHandleDelta)
    Check ($memGrowth -le 12.0 -and $endMemDeltaMb -le 10.0) ("private memory does not grow over {0}s soak (range {1:N1} MB, end delta {2:N1} MB)" -f $SoakSeconds, $memGrowth, $endMemDeltaMb)
    Check (Is-ProcessAlive $proc) 'app is still alive after the soak'

    # Clean quit through the popover Quit control.
    $opened = Open-PopoverCost $hwnd
    Check $opened 'popover opens from the tray icon for clean quit'
    Send-Key $hwnd 0x23 # VK_END -> Quit
    Send-Key $hwnd 0x0D # VK_RETURN
    $exited = $proc.WaitForExit(8000)
    $exitCode = if ($exited) { $proc.ExitCode } else { -1 }
    Check ($exited -and $exitCode -eq 0) ("clean quit through the UI exits with code 0 (exited={0}, code={1})" -f $exited, $exitCode)
    if (-not $exited) { try { $proc.Kill($true) } catch {} }
    Check (-not (Test-Path -LiteralPath $statusPath)) 'clean quit removes the status file'
    $finalLog = Read-TextIfExists $logPath
    Check ($finalLog -match 'whyfy stopped') 'clean quit logs whyfy stopped'
    Check ([WhyfyWin]::CountWindows('WhyfyPopoverWindow', 0) -eq 0) 'no Whyfy window remains after quit'
}
catch {
    $lineNo = $_.InvocationInfo.ScriptLineNumber
    Check $false ("unexpected test error at line {0}: {1}" -f $lineNo, $_.Exception.Message)
}
finally {
    if ($null -ne $proc) {
        try {
            if (-not $proc.HasExited) { $proc.Kill($true); [void]$proc.WaitForExit(3000) }
        } catch {}
        try { $proc.Dispose() } catch {}
    }
    $restoreKey = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($runKeyPath, $true)
    if ($null -ne $restoreKey) {
        try {
            if ($hadWhyfy) {
                $restoreKey.SetValue('Whyfy', $oldWhyfyValue, $oldWhyfyKind)
            } else {
                $restoreKey.DeleteValue('Whyfy', $false)
            }
        } finally { $restoreKey.Close() }
    }
    Write-Report
}

if ($script:failures -ne 0) {
    throw "Windows app integration tests failed ($($script:failures) of $($script:checks) checks)"
}
Write-Host 'Windows app integration tests passed.'
exit 0
