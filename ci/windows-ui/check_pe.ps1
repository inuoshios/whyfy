param(
    [Parameter(Mandatory = $true)]
    [string]$Path,
    [string]$ExpectedVersion = '',
    [string]$ZipPath = ''
)

$ErrorActionPreference = 'Stop'

function Fail([string]$Message) {
    throw "FAIL: $Message"
}

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $ExpectedVersion) {
    $ExpectedVersion = (Get-Content -Raw -LiteralPath (Join-Path $repo 'VERSION')).Trim()
}
if ($ExpectedVersion -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') {
    Fail "invalid expected version '$ExpectedVersion'"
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
$fv = "$($vi.FileVersion)".Trim()
if (-not ($fv -eq $ExpectedVersion -or $fv.StartsWith("$ExpectedVersion."))) {
    Fail "FileVersion is '$fv', expected $ExpectedVersion (from VERSION)"
}
$pv = "$($vi.ProductVersion)".Trim()
if (-not ($pv -eq $ExpectedVersion -or $pv.StartsWith("$ExpectedVersion."))) {
    Fail "ProductVersion is '$pv', expected $ExpectedVersion (from VERSION)"
}
if ($vi.OriginalFilename -ne "whyfy.exe") { Fail "OriginalFilename is '$($vi.OriginalFilename)'" }
if (-not $vi.LegalCopyright) { Fail "LegalCopyright is empty" }
Write-Host "PASS: VERSIONINFO resource matches VERSION $ExpectedVersion ($($vi.ProductName), $($vi.FileVersion), $($vi.OriginalFilename))"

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

# PE import table: list every DLL the exe loads and allow only Windows 10/11
# system DLLs plus VCRUNTIME140.dll, which the user installs with the Microsoft
# Visual C++ Redistributable.
$numSections = [BitConverter]::ToUInt16($bytes, $peOff + 6)
$optSize = [BitConverter]::ToUInt16($bytes, $peOff + 20)
$secOff = $opt + $optSize
$sections = @()
for ($i = 0; $i -lt $numSections; $i++) {
    $s = $secOff + $i * 40
    $sections += [pscustomobject]@{
        VAddr = [BitConverter]::ToUInt32($bytes, $s + 12)
        VSize = [BitConverter]::ToUInt32($bytes, $s + 8)
        RawPtr = [BitConverter]::ToUInt32($bytes, $s + 20)
        RawSize = [BitConverter]::ToUInt32($bytes, $s + 16)
    }
}
function Convert-RvaToOffset([uint32]$Rva) {
    foreach ($sec in $sections) {
        $span = [Math]::Max($sec.VSize, $sec.RawSize)
        if ($Rva -ge $sec.VAddr -and $Rva -lt ($sec.VAddr + $span)) {
            return [int]($sec.RawPtr + ($Rva - $sec.VAddr))
        }
    }
    return -1
}
$importRva = [BitConverter]::ToUInt32($bytes, $opt + 112 + 8)
$importSize = [BitConverter]::ToUInt32($bytes, $opt + 112 + 12)
if ($importRva -eq 0 -or $importSize -eq 0) { Fail "PE import directory is empty" }
$descOff = Convert-RvaToOffset $importRva
if ($descOff -lt 0) { Fail "could not map import directory RVA" }
$imports = New-Object 'System.Collections.Generic.List[string]'
while ($descOff + 20 -le $bytes.Length) {
    $ofThunk = [BitConverter]::ToUInt32($bytes, $descOff)
    $tstamp = [BitConverter]::ToUInt32($bytes, $descOff + 4)
    $fwd = [BitConverter]::ToUInt32($bytes, $descOff + 8)
    $nameRva = [BitConverter]::ToUInt32($bytes, $descOff + 12)
    $firstThunk = [BitConverter]::ToUInt32($bytes, $descOff + 16)
    if ($ofThunk -eq 0 -and $tstamp -eq 0 -and $fwd -eq 0 -and $nameRva -eq 0 -and $firstThunk -eq 0) {
        break
    }
    $nameOff = Convert-RvaToOffset $nameRva
    if ($nameOff -lt 0) { Fail "could not map import DLL name RVA" }
    $sb = New-Object System.Text.StringBuilder
    while ($nameOff -lt $bytes.Length -and $bytes[$nameOff] -ne 0 -and $sb.Length -lt 256) {
        [void]$sb.Append([char]$bytes[$nameOff])
        $nameOff++
    }
    $dll = $sb.ToString()
    if (-not $dll) { Fail "empty import DLL name" }
    if (-not ($imports -contains $dll)) { $imports.Add($dll) }
    $descOff += 20
}
if ($imports.Count -eq 0) { Fail "no imported DLLs found in PE import directory" }
$inboxPattern = '^(kernel32|user32|gdi32|advapi32|shell32|ole32|oleaut32|wlanapi|d2d1|dwrite|windowscodecs|shcore|oleacc|ws2_32|bcrypt|synchronization|ntdll|msvcrt|ucrtbase|combase|comctl32|d3d11|dxgi|rpcrt4|sechost|winmm|propsys|version|userenv)\.dll$|^api-ms-win-'
$vcRuntime = @()
$unexpected = @()
foreach ($dll in $imports) {
    $low = $dll.ToLowerInvariant()
    if ($low -eq 'vcruntime140.dll') {
        $vcRuntime += $dll
    } elseif ($low -notmatch $inboxPattern) {
        $unexpected += $dll
    }
}
Write-Host "Imports: $($imports -join ', ')"
if ($unexpected.Count -gt 0) {
    Fail "exe imports DLL(s) that are neither Windows 10/11 system DLLs nor VCRUNTIME140.dll: $($unexpected -join ', ')"
}
if ($vcRuntime.Count -gt 0) {
    Write-Host "PASS: imports are Windows system DLLs plus VCRUNTIME140.dll, supplied by the installed Microsoft Visual C++ Redistributable"
} else {
    Write-Host "PASS: imports are Windows system DLLs only"
}

if ($ZipPath) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zipFull = (Resolve-Path -LiteralPath $ZipPath).Path
    $zip = [System.IO.Compression.ZipFile]::OpenRead($zipFull)
    try {
        $entries = @($zip.Entries | ForEach-Object { $_.FullName } | Sort-Object)
    } finally {
        $zip.Dispose()
    }
    $dlls = @($entries | Where-Object { $_ -match '(?i)\.dll$' })
    if ($dlls.Count -gt 0) {
        Fail "package zip contains DLL(s), which must not be shipped: $($dlls -join ', ')"
    }
    $expected = @('LICENSE', 'config.example.json', 'readme.txt', 'whyfy.exe') | Sort-Object
    if (($entries -join ',') -ne ($expected -join ',')) {
        Fail "package zip entries are '$($entries -join ', ')', expected '$($expected -join ', ')'"
    }
    Write-Host "PASS: package zip contains no DLLs and has exactly $($expected -join ', ')"
}
