<#
 Builds a portable (no installer) Bytevite zip for Windows x64.
 Result: installer\output\Bytevite-<version>-windows-x64-portable.zip
 Users just unzip anywhere and run bin\bytevite.exe (no Visual Studio needed).
     powershell -ExecutionPolicy Bypass -File installer\build-portable.ps1
 Options: -SkipBuild (reuse existing install dir)
#>
param([switch]$SkipBuild)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
. "$here\package-common.ps1"
$root = Split-Path $here -Parent
Set-Location $root

if (-not (Select-String -Path "$root\src\backend\Backend.cpp" -Pattern 'ApplyBundledSysroot' -Quiet)) {
    throw "Backend.cpp is missing ApplyBundledSysroot (see installer\Backend.cpp.patch.txt)."
}

# MSVC environment (build only)
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -property installationPath
    if (-not $vs) { throw "Visual Studio / Build Tools not found (needed to BUILD)." }
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
    }
}

$inst = "$root\out\windows\install\x64-release"
if (-not $SkipBuild) {
    cmake --preset x64-release;                                  if ($LASTEXITCODE) { throw "configure failed" }
    cmake --build "$root\out\windows\build\x64-release";         if ($LASTEXITCODE) { throw "build failed" }
    cmake --install "$root\out\windows\build\x64-release";       if ($LASTEXITCODE) { throw "install failed" }
}
if (-not (Test-Path "$inst\bin\bytevite.exe")) { throw "bytevite.exe missing from install dir" }

# Sysroot (MSVC CRT + Windows SDK), one-time
if (-not (Test-Path "$here\sysroot\crt\include\vector")) { & "$here\prepare-sysroot-from-vs.ps1" }

# Stage: bin\ lib\ share\ (+ share\bytevite\sysroot) - same layout the installer uses
$ver   = (Select-String -Path "$root\CMakeLists.txt" -Pattern 'VERSION\s+([0-9.]+)').Matches[0].Groups[1].Value
$stage = "$here\output\portable\Bytevite"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Payload $inst "$here\sysroot" $stage
Optimize-Payload $stage
Assert-Payload $stage
Copy-Item "$here\LICENSE" $stage

# Smoke test: build AND run a program with a clean environment (not just --version)
$stagedExe = (Get-ChildItem "$stage\bin\*.exe" | Select-Object -First 1).FullName
& $stagedExe --version
if ($LASTEXITCODE) { throw "portable build failed to run" }
Test-PayloadBuild $stage

$zip = "$here\output\Bytevite-$ver-windows-x64-portable.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path $stage -DestinationPath $zip
Write-Host "`nDone: $zip" -ForegroundColor Green
