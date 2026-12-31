$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$Version = '0.0.27'
$Archive = "blood-$Version-windows-x86_64.zip"
$ExpectedSha256 = '38552892462cdf22eb3e1cf50a91ad9946105e298c2b87b2864ae0acc6eb0051'
$BaseUrl = "https://github.com/anomalyco/blood/releases/download/v$Version"

$work = Join-Path $env:RUNNER_TEMP "blood-download-$Version"
$dest = Join-Path $env:RUNNER_TEMP "blood-$Version"
if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $work | Out-Null

function Get-ReleaseFile {
    param([string]$Url, [string]$Path)
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        try {
            Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing -MaximumRedirection 5
            return
        } catch {
            if ($attempt -eq 3) { throw }
            Start-Sleep -Seconds (2 * $attempt)
        }
    }
}

$checksumsPath = Join-Path $work 'SHA256SUMS.txt'
Get-ReleaseFile "$BaseUrl/SHA256SUMS.txt" $checksumsPath

$manifestSha = $null
foreach ($line in Get-Content -LiteralPath $checksumsPath) {
    $trimmed = $line.Trim()
    if ($trimmed -match '^([0-9a-fA-F]{64})\s+\*?(.+)$') {
        $digest = $Matches[1].ToLowerInvariant()
        $name = $Matches[2].Trim()
        if ($name -eq $Archive) {
            if ($null -ne $manifestSha -and $manifestSha -ne $digest) {
                throw "SHA256SUMS.txt has conflicting entries for $Archive"
            }
            $manifestSha = $digest
        }
    }
}
if ($manifestSha -ne $ExpectedSha256) {
    throw "Published SHA256SUMS.txt digest for $Archive does not match the pinned checksum (got '$manifestSha')"
}

$archivePath = Join-Path $work $Archive
Get-ReleaseFile "$BaseUrl/$Archive" $archivePath
$actualSha = (Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actualSha -ne $ExpectedSha256) {
    throw "SHA-256 mismatch for $Archive`: got $actualSha, expected $ExpectedSha256"
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::OpenRead($archivePath)
try {
    foreach ($entry in $zip.Entries) {
        $name = $entry.FullName
        if ($name.StartsWith('/') -or $name.StartsWith('\') -or $name -match '^[A-Za-z]:' -or $name -match '(^|[\\/])\.\.([\\/]|$)') {
            throw "Archive $Archive contains an unsafe path: $name"
        }
    }
} finally {
    $zip.Dispose()
}

if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
New-Item -ItemType Directory -Force -Path $dest | Out-Null
Expand-Archive -LiteralPath $archivePath -DestinationPath $dest -Force

$binDir = Join-Path $dest 'bin'
$exe = Join-Path $binDir 'blood.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    throw "Archive $Archive did not unpack bin\blood.exe"
}
$versionOutput = & $exe --version
if ($LASTEXITCODE -ne 0) { throw "blood --version failed with exit code $LASTEXITCODE" }
$firstLine = (($versionOutput | Select-Object -First 1) -as [string]).Trim()
if (-not $firstLine.StartsWith("blood $Version ")) {
    throw "Unexpected blood version output: $firstLine"
}

$binDir | Out-File -FilePath $env:GITHUB_PATH -Encoding utf8 -Append
Write-Host "Installed $firstLine from $Archive (sha256 $actualSha) at $binDir"

$llvmCandidates = @()
$clang = Get-Command clang.exe -ErrorAction SilentlyContinue
if ($null -ne $clang) {
    $llvmCandidates += (Split-Path -Parent $clang.Source)
}
$llvmCandidates += 'C:\Program Files\LLVM\bin'
$llvmCandidates += (Join-Path $env:LOCALAPPDATA 'scoop\apps\llvm\current\bin')
foreach ($dir in $llvmCandidates) {
    $dll = Join-Path $dir 'LLVM-C.dll'
    if (Test-Path -LiteralPath $dll) {
        "BLOOD_LLVM_DLL=$dll" | Out-File -FilePath $env:GITHUB_ENV -Encoding utf8 -Append
        Write-Host "Using LLVM-C.dll at $dll"
        break
    }
}
