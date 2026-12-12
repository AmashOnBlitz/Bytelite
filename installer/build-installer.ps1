<#
 Builds Bytelite (Release x64), bundles the toolchain sysroot, and compiles the Inno installer.
 Works from plain PowerShell or a VS Developer prompt:
     powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1
 Options: -SkipBuild (reuse existing install dir)
#>
param([switch]$SkipBuild, [string]$IsccPath)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = Split-Path $here -Parent
Set-Location $root

# 0. Guard: the Backend.cpp patch must be applied or the installed compiler won't be standalone
if (-not (Select-String -Path "$root\src\backend\Backend.cpp" -Pattern 'ApplyBundledSysroot' -Quiet)) {
    throw "Apply installer\Backend.cpp.patch.txt to src\backend\Backend.cpp first."
}

# 1. Load the MSVC environment if cl.exe isn't on PATH (needed for the build only)
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -property installationPath
    if (-not $vs) { throw "Visual Studio / Build Tools not found (needed to BUILD, not to run)." }
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
    }
}

# 2. Configure, build, install
if (-not $SkipBuild) {
    cmake --preset x64-release
    if ($LASTEXITCODE) { throw "configure failed" }
    cmake --build "$root\out\windows\build\x64-release"
    if ($LASTEXITCODE) { throw "build failed" }
    cmake --install "$root\out\windows\build\x64-release"
    if ($LASTEXITCODE) { throw "install failed" }
}
if (-not (Test-Path "$root\out\windows\install\x64-release\bin\bytelite.exe")) { throw "bytelite.exe missing from install dir" }

# 3. Sysroot (one-time)
if (-not (Test-Path "$here\sysroot\crt\include\vector")) { & "$here\prepare-sysroot-from-vs.ps1" }

# 4. Compile installer
$iscc = $null
if ($IsccPath -and (Test-Path $IsccPath)) { $iscc = $IsccPath }
if (-not $iscc) {
    $dirs = @("${env:ProgramFiles(x86)}", $env:ProgramFiles, "$env:LOCALAPPDATA\Programs")
    foreach ($d in $dirs) {
        $f = Get-ChildItem "$d\Inno Setup*\ISCC.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($f) { $iscc = $f.FullName; break }
    }
}
if (-not $iscc) { $c = Get-Command ISCC.exe -ErrorAction SilentlyContinue; if ($c) { $iscc = $c.Source } }
if (-not $iscc) { throw "ISCC.exe not found. Re-run with -IsccPath 'C:\path\to\ISCC.exe' (find it: Get-ChildItem C:\ -Recurse -Filter ISCC.exe -ErrorAction SilentlyContinue)" }
Write-Host "Using $iscc"
& $iscc "$here\bytelite.iss"
if ($LASTEXITCODE) { throw "ISCC failed" }
Write-Host "`nDone: $here\output" -ForegroundColor Green
