<#
 Builds Bytevite (Release x64), bundles the toolchain sysroot, then produces BOTH installers:
   - Inno Setup  -> installer\output\Bytevite-Setup-<ver>.exe
   - MSIX        -> installer\output\Bytevite-<ver>.0-x64.msix   (via build-msix.ps1)
 Works from plain PowerShell or a VS Developer prompt:
     powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1
 Options:
   -SkipBuild            reuse existing install dir
   -NoInno / -NoMsix     build only one of the two packages
   -IsccPath <path>      explicit ISCC.exe. Auto-detected from ProgramFiles / LocalAppData / PATH,
                         falling back to the built-in default (C:\Amash\Apps\Temporary\Inno Setup 6\ISCC.exe).
   -Store                MSIX is built as an UNSIGNED Microsoft Store package using config\store.psd1
                         (default: self-signed dev MSIX for local testing)
   -PfxPath <pfx> -PfxPassword <pw>   (dev MSIX only) your own code-signing cert instead of the self-signed one
   -LlvmRoot <path>    LLVM/Clang install root (folder containing bin\clang.exe). Resolution order:
                       -LlvmRoot > $env:BYTELET_LLVM_ROOT > clang.exe on PATH > %ProgramFiles%\LLVM
                       > built-in default (C:\Amash\Programs\Environments\LLVM_CLANG).
   -Clean              Wipe out\windows\build\x64-release before configuring. Use this once after
                       switching compilers (e.g. after the "you have changed variables that require
                       your cache to be deleted" message) to stop CMake from re-running twice.
 Release settings (version, publisher, Store identity, dev cert) live in installer\config\*.psd1
#>
param(
    [switch]$SkipBuild,
    [switch]$NoInno,
    [switch]$NoMsix,
    [string]$IsccPath,
    [switch]$Store,
    [string]$PfxPath,
    [string]$PfxPassword,
    [string]$LlvmRoot,
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
. "$here\package-common.ps1"
$root = Split-Path $here -Parent
Set-Location $root
if ($NoInno -and $NoMsix) { throw "Nothing to do: both -NoInno and -NoMsix were given." }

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

# 1a. Make LLVM/Clang findable from a plain shell.
# VS IDE sets BYTELET_LLVM_ROOT (or CMAKE_PREFIX_PATH) in its own CMake settings, so the same
# project builds fine inside VS but fails from PowerShell / x64 Native prompt because the env
# var is missing. CMake then wipes the cache on the compiler switch (vcvars -> cl.exe) and the
# re-run can't find LLVM. Auto-detect or accept -LlvmRoot and propagate it to the environment.
if (-not $LlvmRoot -and $env:BYTELET_LLVM_ROOT) { $LlvmRoot = $env:BYTELET_LLVM_ROOT }
if (-not $LlvmRoot) {
    # Look for clang.exe on PATH first, then common install locations.
    $c = Get-Command clang.exe -ErrorAction SilentlyContinue
    if ($c) {
        $LlvmRoot = Split-Path (Split-Path $c.Source -Parent) -Parent
    } else {
        foreach ($p in @(
            "${env:ProgramFiles}\LLVM",
            "${env:ProgramFiles(x86)}\LLVM",
            "$env:LocalAppData\Programs\LLVM"
        )) {
            if ($p -and (Test-Path "$p\bin\clang.exe")) { $LlvmRoot = $p; break }
        }
    }
}
# Author's default (personal dev machine). Used when nothing else is set, so `BUILD.cmd`
# works with no flags on the maintainer's box. Override with -LlvmRoot or $env:BYTELET_LLVM_ROOT.
if (-not $LlvmRoot) {
    $defaultLlvm = 'C:\Amash\Programs\Environments\LLVM_CLANG'
    if (Test-Path "$defaultLlvm\bin\clang.exe") { $LlvmRoot = $defaultLlvm }
}
if ($LlvmRoot) {
    if (-not (Test-Path "$LlvmRoot\bin\clang.exe")) {
        throw "-LlvmRoot '$LlvmRoot' doesn't contain bin\clang.exe. Pass the LLVM install root (e.g. C:\Amash\Programs\Environments\LLVM_CLANG)."
    }
    [Environment]::SetEnvironmentVariable('BYTELET_LLVM_ROOT', $LlvmRoot, 'Process')
    # Also help find_package(LLVM CONFIG) / find_package(Clang CONFIG) locate the cmake exports.
    $cmakeDir = "$LlvmRoot\lib\cmake"
    if (Test-Path $cmakeDir) {
        $existing = [Environment]::GetEnvironmentVariable('CMAKE_PREFIX_PATH', 'Process')
        $new = if ($existing) { "$cmakeDir;$existing" } else { $cmakeDir }
        [Environment]::SetEnvironmentVariable('CMAKE_PREFIX_PATH', $new, 'Process')
    }
    Write-Host "LLVM root: $LlvmRoot" -ForegroundColor Cyan
} elseif (-not $env:BYTELET_LLVM_ROOT) {
    Write-Warning "BYTELET_LLVM_ROOT not set and LLVM not on PATH. If configure fails with 'LLVM/Clang not found', pass -LlvmRoot 'C:\path\to\llvm' (the folder containing bin\clang.exe)."
}

# 1b. Optional: wipe the build dir so CMake doesn't have to detect a compiler switch and re-run.
#     Use this if you see 'You have changed variables that require your cache to be deleted'.
$buildDir = "$root\out\windows\build\x64-release"
if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
    Write-Host "Wiped $buildDir (-Clean)" -ForegroundColor Cyan
}

# 2. Configure, build, install (once, shared by both packages)
if (-not $SkipBuild) {
    cmake --preset x64-release
    if ($LASTEXITCODE) { throw "configure failed" }
    cmake --build "$root\out\windows\build\x64-release"
    if ($LASTEXITCODE) { throw "build failed" }
    cmake --install "$root\out\windows\build\x64-release"
    if ($LASTEXITCODE) { throw "install failed" }
}
if (-not (Test-Path "$root\out\windows\install\x64-release\bin\bytevite.exe")) { throw "bytevite.exe missing from install dir" }

# 3. Sysroot (one-time)
if (-not (Test-Path "$here\sysroot\crt\include\vector")) { & "$here\prepare-sysroot-from-vs.ps1" }

# 3a. The Inno script packs the sysroot as-is: make sure it is complete before packaging
Assert-Sysroot "$here\sysroot"

# 3b. Feed config\app.psd1 to the Inno script (single source of truth for version / publisher)
$app = Import-PowerShellDataFile "$here\config\app.psd1"
$gen = @(
    '; Generated by build-installer.ps1 from config\app.psd1 - do not edit.',
    "#define AppName    `"$($app.AppName)`"",
    "#define AppVersion `"$($app.Version)`"",
    "#define Publisher  `"$($app.Publisher)`""
)
Set-Content -Path "$here\config\release.generated.iss" -Value $gen -Encoding ASCII

# 4. Package. Each target runs independently so one failing doesn't discard the other's output.
$failures = @()

if (-not $NoInno) {
    try {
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
        # Author's default (personal dev machine). Override with -IsccPath.
        if (-not $iscc) {
            $defaultIscc = 'C:\Amash\Apps\Temporary\Inno Setup 6\ISCC.exe'
            if (Test-Path $defaultIscc) { $iscc = $defaultIscc }
        }
        if (-not $iscc) { throw "ISCC.exe not found. Re-run with -IsccPath 'C:\path\to\ISCC.exe' (find it: Get-ChildItem C:\ -Recurse -Filter ISCC.exe -ErrorAction SilentlyContinue)" }
        Write-Host "`n== Inno Setup ==" -ForegroundColor Cyan
        Write-Host "Using $iscc"
        & $iscc "$here\bytevite.iss"
        if ($LASTEXITCODE) { throw "ISCC failed" }
    } catch { $failures += "Inno: $($_.Exception.Message)"; Write-Host "Inno failed: $($_.Exception.Message)" -ForegroundColor Red }
}

if (-not $NoMsix) {
    try {
        Write-Host "`n== MSIX ==" -ForegroundColor Cyan
        $msixArgs = @{ SkipBuild = $true }   # already built above
        if ($Store)       { $msixArgs.Store = $true }
        if ($PfxPath)     { $msixArgs.PfxPath = $PfxPath }
        if ($PfxPassword) { $msixArgs.PfxPassword = $PfxPassword }
        & "$here\build-msix.ps1" @msixArgs
    } catch { $failures += "MSIX: $($_.Exception.Message)"; Write-Host "MSIX failed: $($_.Exception.Message)" -ForegroundColor Red }
}

if ($failures.Count) { throw ("Some packages failed:`n  " + ($failures -join "`n  ")) }
Write-Host "`nDone: $here\output" -ForegroundColor Green
Get-ChildItem "$here\output" -File | Where-Object { $_.Extension -in '.exe', '.msix' } |
    ForEach-Object { Write-Host ("  {0}  ({1:N0} MB)" -f $_.Name, ($_.Length / 1MB)) }
