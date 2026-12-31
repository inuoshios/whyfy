param(
    [Parameter(Mandatory = $true)]
    [string]$Path
)

$ErrorActionPreference = 'Stop'

function Fail([string]$Message) {
    Write-Host "FAIL: $Message"
    exit 1
}

$full = (Resolve-Path -LiteralPath $Path).Path
$bytes = [System.IO.File]::ReadAllBytes($full)
if ($bytes.Length -lt 4096) { Fail "file is too small to be a PE image" }
if ($bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) { Fail "missing MZ signature" }
$peOff = [BitConverter]::ToInt32($bytes, 0x3C)
if ($peOff -lt 0 -or $peOff + 24 -gt $bytes.Length) { Fail "invalid PE header offset" }
if ([System.Text.Encoding]::ASCII.GetString($bytes, $peOff, 4) -ne "PE`0`0") { Fail "missing PE signature" }
$opt = $peOff + 24
$magic = [BitConverter]::ToUInt16($bytes, $opt)
if ($magic -ne 0x20B) { Fail ("expected PE32+ optional header, got 0x{0:X}" -f $magic) }
$subsystem = [BitConverter]::ToUInt16($bytes, $opt + 68)
if ($subsystem -ne 2) { Fail "PE subsystem is $subsystem, expected 2 (IMAGE_SUBSYSTEM_WINDOWS_GUI)" }
Write-Host "PASS: PE32+ Windows GUI subsystem (no console window on double-click)"

$vi = (Get-Item -LiteralPath $full).VersionInfo
if ($vi.ProductName -ne "Whyfy") { Fail "ProductName is '$($vi.ProductName)', expected 'Whyfy'" }
if ($vi.FileDescription -ne "Whyfy Wi-Fi switcher") { Fail "FileDescription is '$($vi.FileDescription)'" }
if (-not $vi.FileVersion.StartsWith("1.0.6")) { Fail "FileVersion is '$($vi.FileVersion)'" }
if (-not $vi.ProductVersion.StartsWith("1.0.6")) { Fail "ProductVersion is '$($vi.ProductVersion)'" }
if ($vi.OriginalFilename -ne "whyfy.exe") { Fail "OriginalFilename is '$($vi.OriginalFilename)'" }
if (-not $vi.LegalCopyright) { Fail "LegalCopyright is empty" }
Write-Host "PASS: VERSIONINFO resource ($($vi.ProductName), $($vi.FileVersion), $($vi.OriginalFilename))"

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class PeRes {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr LoadLibraryExW(string path, IntPtr hFile, uint flags);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool FreeLibrary(IntPtr hModule);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr FindResourceW(IntPtr hModule, IntPtr name, IntPtr type);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern IntPtr LoadResource(IntPtr hModule, IntPtr hResInfo);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern IntPtr LockResource(IntPtr hResData);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern uint SizeofResource(IntPtr hModule, IntPtr hResInfo);
}
"@

$h = [PeRes]::LoadLibraryExW($full, [IntPtr]::Zero, 0x22)
if ($h -eq [IntPtr]::Zero) { Fail "LoadLibraryExW failed for resource inspection" }
try {
    $RT_ICON = [IntPtr]3
    $RT_GROUP_ICON = [IntPtr]14
    $RT_VERSION = [IntPtr]16
    $RT_MANIFEST = [IntPtr]24
    $ID_MAIN = [IntPtr]1

    $grp = [PeRes]::FindResourceW($h, $ID_MAIN, $RT_GROUP_ICON)
    $ico = [PeRes]::FindResourceW($h, $ID_MAIN, $RT_ICON)
    if ($grp -eq [IntPtr]::Zero -or $ico -eq [IntPtr]::Zero) { Fail "RT_GROUP_ICON/RT_ICON resource missing" }
    if ([PeRes]::FindResourceW($h, $ID_MAIN, $RT_VERSION) -eq [IntPtr]::Zero) { Fail "RT_VERSION resource missing" }
    Write-Host "PASS: RT_GROUP_ICON and RT_ICON resources are embedded"

    $manInfo = [PeRes]::FindResourceW($h, $ID_MAIN, $RT_MANIFEST)
    if ($manInfo -eq [IntPtr]::Zero) { Fail "RT_MANIFEST resource missing" }
    $size = [PeRes]::SizeofResource($h, $manInfo)
    if ($size -eq 0) { Fail "manifest resource is empty" }
    $res = [PeRes]::LoadResource($h, $manInfo)
    $ptr = [PeRes]::LockResource($res)
    if ($ptr -eq [IntPtr]::Zero) { Fail "manifest resource could not be locked" }
    $buf = New-Object byte[] $size
    [System.Runtime.InteropServices.Marshal]::Copy($ptr, $buf, 0, [int]$size)
    $manifest = [System.Text.Encoding]::UTF8.GetString($buf)
    foreach ($needle in @("PerMonitorV2", "true/pm", "asInvoker", "activeCodePage", "longPathAware")) {
        if (-not $manifest.Contains($needle)) { Fail "manifest missing '$needle'" }
    }
    Write-Host "PASS: RT_MANIFEST has PerMonitorV2 DPI awareness and asInvoker"
}
finally {
    [void][PeRes]::FreeLibrary($h)
}
