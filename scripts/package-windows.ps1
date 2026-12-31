param(
    [string]$Exe = 'build/whyfy.exe',
    [string]$OutDir = 'dist'
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$version = (Get-Content -Raw -LiteralPath (Join-Path $repo 'VERSION')).Trim()
if ($version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') {
    throw "VERSION must be MAJOR.MINOR.PATCH, got '$version'"
}

$mainText = Get-Content -Raw -LiteralPath (Join-Path $repo 'main.blood')
$mainMatch = [regex]::Match($mainText, 'const VERSION: str = "([^"]+)"')
if (-not $mainMatch.Success -or $mainMatch.Groups[1].Value -ne $version) {
    throw "main.blood VERSION does not match VERSION file ($version)"
}
$pkgText = Get-Content -Raw -LiteralPath (Join-Path $repo 'package.blood')
$pkgMatch = [regex]::Match($pkgText, 'version:\s*"([^"]+)"')
if (-not $pkgMatch.Success -or $pkgMatch.Groups[1].Value -ne $version) {
    throw "package.blood version does not match VERSION file ($version)"
}

$exePath = if ([System.IO.Path]::IsPathRooted($Exe)) { $Exe } else { Join-Path $repo $Exe }
$exePath = (Resolve-Path -LiteralPath $exePath).Path
$vi = (Get-Item -LiteralPath $exePath).VersionInfo
if ($vi.ProductName -ne 'Whyfy') { throw "exe ProductName is '$($vi.ProductName)', expected 'Whyfy'" }
if ($vi.FileDescription -ne 'Whyfy Wi-Fi switcher') { throw "exe FileDescription is '$($vi.FileDescription)'" }
$fv = "$($vi.FileVersion)".Trim()
if (-not ($fv -eq $version -or $fv.StartsWith("$version."))) { throw "exe FileVersion '$fv' does not match VERSION $version" }
$pv = "$($vi.ProductVersion)".Trim()
if (-not ($pv -eq $version -or $pv.StartsWith("$version."))) { throw "exe ProductVersion '$pv' does not match VERSION $version" }
if ($vi.OriginalFilename -ne 'whyfy.exe') { throw "exe OriginalFilename is '$($vi.OriginalFilename)'" }

function Get-PeImports([string]$Path) {
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
    $opt = $peOff + 24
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
    function Convert-Rva([uint32]$Rva) {
        foreach ($sec in $sections) {
            $span = [Math]::Max($sec.VSize, $sec.RawSize)
            if ($Rva -ge $sec.VAddr -and $Rva -lt ($sec.VAddr + $span)) {
                return [int]($sec.RawPtr + ($Rva - $sec.VAddr))
            }
        }
        return -1
    }
    $importRva = [BitConverter]::ToUInt32($bytes, $opt + 112 + 8)
    $descOff = Convert-Rva $importRva
    $names = New-Object 'System.Collections.Generic.List[string]'
    if ($descOff -lt 0) { return $names }
    while ($descOff + 20 -le $bytes.Length) {
        $allZero = $true
        for ($k = 0; $k -lt 5; $k++) {
            if ([BitConverter]::ToUInt32($bytes, $descOff + $k * 4) -ne 0) { $allZero = $false }
        }
        if ($allZero) { break }
        $nameRva = [BitConverter]::ToUInt32($bytes, $descOff + 12)
        $nameOff = Convert-Rva $nameRva
        if ($nameOff -ge 0) {
            $sb = New-Object System.Text.StringBuilder
            while ($nameOff -lt $bytes.Length -and $bytes[$nameOff] -ne 0 -and $sb.Length -lt 256) {
                [void]$sb.Append([char]$bytes[$nameOff])
                $nameOff++
            }
            $dll = $sb.ToString()
            if ($dll -and -not ($names -contains $dll)) { $names.Add($dll) }
        }
        $descOff += 20
    }
    return $names
}

function Find-VcRuntimeDll([string]$Name) {
    $redistRoots = New-Object 'System.Collections.Generic.List[string]'
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $inst = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($inst) { $redistRoots.Add((Join-Path ($inst | Select-Object -First 1) 'VC\Redist\MSVC')) }
    }
    $vcInstall = [Environment]::GetEnvironmentVariable('VCINSTALLDIR')
    if ($vcInstall) { $redistRoots.Add((Join-Path $vcInstall 'Redist\MSVC')) }
    $vsInstall = [Environment]::GetEnvironmentVariable('VSINSTALLDIR')
    if ($vsInstall) { $redistRoots.Add((Join-Path $vsInstall 'VC\Redist\MSVC')) }
    foreach ($redist in $redistRoots) {
        if (-not (Test-Path -LiteralPath $redist)) { continue }
        $found = Get-ChildItem -LiteralPath $redist -Recurse -File -Filter $Name -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\x64\\Microsoft\.VC[0-9]+\.CRT\\' } |
            Sort-Object FullName -Descending | Select-Object -First 1
        if ($found) { return $found.FullName }
    }
    return $null
}

function Assert-MicrosoftSigned([string]$Path) {
    $sig = Get-AuthenticodeSignature -LiteralPath $Path
    if ($null -eq $sig -or $sig.Status -ne [System.Management.Automation.SignatureStatus]::Valid) {
        $status = if ($null -eq $sig) { 'no signature object' } else { $sig.Status }
        throw "bundled runtime DLL '$Path' does not have a valid Authenticode signature (status: $status)"
    }
    $cert = $sig.SignerCertificate
    if ($null -eq $cert -or $cert.Subject -notmatch '(^|,\s*)CN=Microsoft Corporation(,|$)' -or
        $cert.Subject -notmatch '(^|,\s*)O=Microsoft Corporation(,|$)') {
        $subject = if ($null -eq $cert) { '' } else { $cert.Subject }
        throw "bundled runtime DLL '$Path' is not signed by Microsoft Corporation (subject: '$subject')"
    }
    Write-Host "Verified valid Microsoft Authenticode signature on $Path ($($cert.Subject))"
}

$inboxPattern = '^(kernel32|user32|gdi32|advapi32|shell32|ole32|oleaut32|wlanapi|d2d1|dwrite|windowscodecs|shcore|oleacc|ws2_32|bcrypt|synchronization|ntdll|msvcrt|ucrtbase|combase|comctl32|d3d11|dxgi|rpcrt4|sechost|winmm|propsys|version|userenv)\.dll$|^api-ms-win-'
$imports = Get-PeImports $exePath
if ($imports.Count -eq 0) { throw 'could not read the exe import table' }
$runtimeDlls = @()
foreach ($dll in $imports) {
    $low = $dll.ToLowerInvariant()
    if ($low -notmatch $inboxPattern) {
        $runtimeDlls += $dll
    }
}
Write-Host "Exe imports: $($imports -join ', ')"
Write-Host "Bundled runtime DLLs: $(if ($runtimeDlls.Count -gt 0) { $runtimeDlls -join ', ' } else { 'none' })"

$outPath = if ([System.IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path $repo $OutDir }
New-Item -ItemType Directory -Force -Path $outPath | Out-Null
$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("whyfy-pkg-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath $exePath -Destination (Join-Path $stage 'whyfy.exe')
    foreach ($dll in $runtimeDlls) {
        $source = Find-VcRuntimeDll $dll
        if (-not $source) {
            throw "exe imports $dll, which is not a Windows 10/11 inbox DLL, and no copy was found under the Visual Studio VC\Redist folder"
        }
        Assert-MicrosoftSigned $source
        Write-Host "Bundling $dll from $source"
        Copy-Item -LiteralPath $source -Destination (Join-Path $stage $dll)
    }
    $readme = Get-Content -Raw -LiteralPath (Join-Path $repo 'packaging/windows/readme.txt')
    $readme = $readme.Replace('@VERSION@', $version)
    [System.IO.File]::WriteAllText((Join-Path $stage 'readme.txt'), $readme, [System.Text.UTF8Encoding]::new($false))
    $notices = Get-Content -Raw -LiteralPath (Join-Path $repo 'packaging/windows/THIRD-PARTY-NOTICES.txt')
    $notices = $notices.Replace('@VERSION@', $version)
    [System.IO.File]::WriteAllText((Join-Path $stage 'THIRD-PARTY-NOTICES.txt'), $notices, [System.Text.UTF8Encoding]::new($false))
    Copy-Item -LiteralPath (Join-Path $repo 'install/config.example.json') -Destination (Join-Path $stage 'config.example.json')

    $zipName = "whyfy-$version-windows-x64.zip"
    $zipPath = Join-Path $outPath $zipName
    if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::CreateFromDirectory($stage, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)

    $zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        $names = @($zip.Entries | ForEach-Object { $_.FullName } | Sort-Object)
        $expected = @('THIRD-PARTY-NOTICES.txt', 'config.example.json', 'readme.txt', 'whyfy.exe') + @($runtimeDlls)
        if (-not ($names -contains 'THIRD-PARTY-NOTICES.txt')) {
            throw 'zip is missing THIRD-PARTY-NOTICES.txt for the bundled Microsoft runtime'
        }
        $expected = @($expected | Sort-Object)
        if (($names -join ',') -ne ($expected -join ',')) {
            throw "zip entries are '$($names -join ', ')', expected '$($expected -join ', ')'"
        }
    } finally {
        $zip.Dispose()
    }

    $hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    $shaPath = "$zipPath.sha256"
    [System.IO.File]::WriteAllText($shaPath, "$hash  $zipName`n", [System.Text.UTF8Encoding]::new($false))
    Write-Host "Packaged $zipPath"
    Write-Host "SHA-256 $hash"
}
finally {
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
}
