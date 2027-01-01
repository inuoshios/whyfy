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

$outPath = if ([System.IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path $repo $OutDir }
New-Item -ItemType Directory -Force -Path $outPath | Out-Null
$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("whyfy-pkg-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath $exePath -Destination (Join-Path $stage 'whyfy.exe')
    $readme = Get-Content -Raw -LiteralPath (Join-Path $repo 'packaging/windows/readme.txt')
    $readme = $readme.Replace('@VERSION@', $version)
    [System.IO.File]::WriteAllText((Join-Path $stage 'readme.txt'), $readme, [System.Text.UTF8Encoding]::new($false))
    Copy-Item -LiteralPath (Join-Path $repo 'install/config.example.json') -Destination (Join-Path $stage 'config.example.json')
    Copy-Item -LiteralPath (Join-Path $repo 'LICENSE') -Destination (Join-Path $stage 'LICENSE')

    $zipName = "whyfy-$version-windows-x64.zip"
    $zipPath = Join-Path $outPath $zipName
    if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::CreateFromDirectory($stage, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)

    $zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        $names = @($zip.Entries | ForEach-Object { $_.FullName } | Sort-Object)
        $dlls = @($names | Where-Object { $_ -match '(?i)\.dll$' })
        if ($dlls.Count -gt 0) {
            throw "zip contains DLL(s) that must not be shipped: $($dlls -join ', ')"
        }
        $expected = @('LICENSE', 'config.example.json', 'readme.txt', 'whyfy.exe') | Sort-Object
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
