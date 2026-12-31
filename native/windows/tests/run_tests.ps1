# Build and run the Windows native tests with the Windows SDK toolchain.
# Uses AddressSanitizer when the installed Clang supports it.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
Set-Location $repo

function Invoke-Native {
    param([string]$FilePath, [string[]]$Arguments)
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = & $FilePath @Arguments 2>&1
        foreach ($line in @($output)) {
            if ($null -ne $line) {
                Write-Host $line
            }
        }
        return $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $old
    }
}

# Pull INCLUDE/LIB/PATH from Visual Studio's x64 developer environment.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw 'vswhere.exe not found; cannot find the Visual Studio C++ toolchain'
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw 'Visual Studio with x64 C++ tools not found'
}
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}
$outDir = Join-Path $repo 'build\windows-native-tests'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$envBatch = Join-Path $outDir 'vcvars_env.bat'
Set-Content -Path $envBatch -Encoding Ascii -Value @(
    '@echo off',
    "call `"$vcvars`" >nul",
    'if errorlevel 1 exit /b 1',
    'set'
)
$oldErrorAction = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$envLines = & cmd.exe /d /c $envBatch
$vcvarsRc = $LASTEXITCODE
$ErrorActionPreference = $oldErrorAction
if ($vcvarsRc -ne 0) {
    throw "vcvars64.bat failed with exit code $vcvarsRc"
}
foreach ($line in $envLines) {
    $eq = $line.IndexOf('=')
    if ($eq -gt 0) {
        $name = $line.Substring(0, $eq)
        $value = $line.Substring($eq + 1)
        Set-Item -Path "Env:$name" -Value $value
    }
}

$clangCandidates = New-Object 'System.Collections.Generic.List[string]'
$cmd = Get-Command clang.exe -ErrorAction SilentlyContinue
if ($null -ne $cmd) {
    $clangCandidates.Add($cmd.Source)
}
$patterns = @(
    "$env:ProgramFiles\LLVM\bin\clang.exe",
    "${env:ProgramFiles(x86)}\LLVM\bin\clang.exe",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\Enterprise\VC\Tools\Llvm\x64\bin\clang.exe",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\Professional\VC\Tools\Llvm\x64\bin\clang.exe",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang.exe",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin\clang.exe",
    "$env:LOCALAPPDATA\Programs\LLVM\bin\clang.exe"
)
foreach ($pattern in $patterns) {
    Get-ChildItem -Path $pattern -ErrorAction SilentlyContinue | ForEach-Object {
        $clangCandidates.Add($_.FullName)
    }
}
$clang = $clangCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $clang) {
    throw 'clang.exe not found; Blood requires Clang on Windows and so do these tests'
}
$env:PATH = (Split-Path $clang) + ';' + $env:PATH
Write-Host "Using clang: $clang"

# Put Clang's matching ASan runtime DLL next to the test executable so the
# Windows loader cannot pick up a stale copy from PATH.
$resourceDir = ''
$oldErrorAction = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$resLines = & $clang -print-resource-dir 2>$null
$resRc = $LASTEXITCODE
$ErrorActionPreference = $oldErrorAction
if ($resRc -eq 0 -and $null -ne $resLines) {
    $resourceDir = (@($resLines) | Select-Object -First 1).ToString().Trim()
}
$runtimeDirs = @()
if ($resourceDir) {
    $runtimeDirs += (Join-Path $resourceDir 'lib\windows')
}
$runtimeDirs += (Split-Path $clang -Parent)
$copiedAsan = $false
foreach ($dir in $runtimeDirs) {
    if (-not (Test-Path $dir)) {
        continue
    }
    $dll = Join-Path $dir 'clang_rt.asan_dynamic-x86_64.dll'
    if (Test-Path $dll) {
        Copy-Item -Force $dll (Join-Path $outDir 'clang_rt.asan_dynamic-x86_64.dll')
        Write-Host "Copied ASan runtime: $dll"
        $copiedAsan = $true
        break
    }
}
if (-not $copiedAsan) {
    Write-Host "ASan runtime DLL not found (resource dir: '$resourceDir')"
    $runtimeWin = if ($resourceDir) { Join-Path $resourceDir 'lib\windows' } else { '' }
    if ($runtimeWin -and (Test-Path $runtimeWin)) {
        Get-ChildItem -Path $runtimeWin -Filter 'clang_rt.asan*' -ErrorAction SilentlyContinue |
            Select-Object -First 10 |
            ForEach-Object { Write-Host "  runtime file: $($_.Name)" }
    }
}

$common = @(
    '--target=x86_64-pc-windows-msvc',
    '-std=c11',
    '-Wall',
    '-Wextra',
    '-Werror',
    '-DWIN32_LEAN_AND_MEAN',
    '-D_CRT_SECURE_NO_WARNINGS',
    '-DWF_WIFI_TEST'
)
$libs = @('-lwlanapi', '-lshell32', '-ladvapi32', '-lole32', '-luser32')
$sources = @(
    'native\windows\wifi.c',
    'native\windows\sys.c',
    'native\windows\tests\windows_native_tests.c'
)

# Probe AddressSanitizer availability (compile and run a tiny program). Try
# the static runtime first as well as Clang's default on Windows.
$probeSrc = Join-Path $outDir 'asan_probe.c'
Set-Content -Path $probeSrc -Value 'int main(void) { return 0; }' -Encoding Ascii
$probeExe = Join-Path $outDir 'asan_probe.exe'
$asanFlags = @()
$asan = $false
$asanReason = 'not supported'
$asanAttempts = @(
    @('-fsanitize=address'),
    @('-fsanitize=address', '-static-libsan'),
    @('-fsanitize=address', '-static-libasan'),
    @('-fsanitize=address', '-shared-libasan')
)
foreach ($attempt in $asanAttempts) {
    if (Test-Path $probeExe) {
        Remove-Item -Force $probeExe
    }
    $rc = Invoke-Native $clang ($common + $attempt + @('-g', '-O1', $probeSrc, '-o', $probeExe))
    if ($rc -ne 0 -or -not (Test-Path $probeExe)) {
        $asanReason = "compile exit code $rc with $($attempt -join ' ')"
        continue
    }
    $runRc = Invoke-Native $probeExe @()
    if ($runRc -eq 0) {
        $asan = $true
        $asanFlags = @($attempt + @('-fno-omit-frame-pointer', '-g', '-O1'))
        break
    }
    $asanReason = "runtime exit code $runRc with $($attempt -join ' ')"
}
if ($asan) {
    Write-Host "AddressSanitizer: available ($($asanFlags -join ' ')), building tests with it"
} else {
    Write-Host "AddressSanitizer: unavailable ($asanReason), building tests without it"
}

$testExe = Join-Path $outDir 'windows_native_tests.exe'
$compileFlags = @($common)
if ($asan) {
    $compileFlags += $asanFlags
}
$compileArgs = $compileFlags + $sources + @('-o', $testExe) + $libs
$rc = Invoke-Native $clang $compileArgs
if ($rc -ne 0) {
    throw "Failed to compile Windows native tests (exit code $rc)"
}

if (-not (Test-Path -LiteralPath $testExe -PathType Leaf)) {
    throw "Compiled Windows native test executable is missing: $testExe"
}

# Snapshot HKCU Run\Whyfy so the real registry tests are restored even if the
# test program crashes or aborts (which can skip the C cleanup path).
$runKeyPath = 'Software\Microsoft\Windows\CurrentVersion\Run'
$runKeyExisted = $false
$savedRunValue = $null
$savedRunKind = [Microsoft.Win32.RegistryValueKind]::String
$runKey = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($runKeyPath, $false)
if ($null -ne $runKey) {
    try {
        $names = $runKey.GetValueNames()
        if ($names -contains 'Whyfy') {
            $runKeyExisted = $true
            $savedRunValue = $runKey.GetValue('Whyfy', $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            $savedRunKind = $runKey.GetValueKind('Whyfy')
        }
    } finally {
        $runKey.Close()
    }
}

$env:ASAN_OPTIONS = 'halt_on_error=1:detect_leaks=0'
$testStarted = $false
try {
    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $testExe
    $psi.WorkingDirectory = $repo
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    try {
        $proc = [System.Diagnostics.Process]::Start($psi)
    } catch {
        throw "Failed to start Windows native tests ($testExe): $($_.Exception.Message)"
    }
    if ($null -eq $proc) {
        throw "Failed to start Windows native tests ($testExe): no process was created"
    }
    $testStarted = $true
    $outTask = $proc.StandardOutput.ReadToEndAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()
    $proc.WaitForExit()
    $outText = $outTask.GetAwaiter().GetResult()
    $errText = $errTask.GetAwaiter().GetResult()
    if ($outText) {
        Write-Host -NoNewline $outText
    }
    if ($errText) {
        Write-Host -NoNewline $errText
    }
    $testRc = $proc.ExitCode
    if ($null -eq $testRc) {
        throw 'Windows native tests did not report an exit code'
    }
    if ($testRc -ne 0) {
        throw "Windows native tests failed (exit code $testRc)"
    }
} finally {
    $restoreKey = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($runKeyPath, $true)
    if ($null -ne $restoreKey) {
        try {
            if ($runKeyExisted) {
                $restoreKey.SetValue('Whyfy', $savedRunValue, $savedRunKind)
            } else {
                $restoreKey.DeleteValue('Whyfy', $false)
            }
        } finally {
            $restoreKey.Close()
        }
    } elseif ($runKeyExisted) {
        Write-Host "Could not open HKCU\$runKeyPath to restore the Whyfy Run value"
        throw "Could not restore HKCU\$runKeyPath\Whyfy"
    }
    if (-not $testStarted) {
        Write-Host 'Windows native test process did not start.'
    }
}
Write-Host 'Windows native tests passed.'
