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
   -VcpkgRoot <path>   vcpkg install root (folder containing scripts\buildsystems\vcpkg.cmake).
                       Resolution order: -VcpkgRoot > $env:VCPKG_ROOT > built-in default
                       (C:\Amash\Programs\Environments\vcpkg) > common Windows locations.
                       Sets VCPKG_ROOT and passes -DCMAKE_TOOLCHAIN_FILE / -DVCPKG_TARGET_TRIPLET
                       to cmake so zlib / zstd / libxml2 are found from a plain shell.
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
    [string]$VcpkgRoot,
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
. "$here\package-common.ps1"

# Polyfill: when launched from a pwsh 7 window, powershell.exe (5.1) inherits pwsh's PSModulePath and
# can fail to autoload Import-PowerShellDataFile. Child scripts (build-msix.ps1) inherit this function too.
if (-not (Get-Command Import-PowerShellDataFile -ErrorAction SilentlyContinue)) {
    function Import-PowerShellDataFile {
        param([Parameter(Mandatory, Position = 0)][string]$Path)
        $text = [System.IO.File]::ReadAllText((Resolve-Path -LiteralPath $Path).ProviderPath)
        & ([scriptblock]::Create($text))
    }
}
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

# 1c. Make vcpkg findable from a plain shell.
# Same story as LLVM: VS IDE sets VCPKG_ROOT (and reads CMakePresets.json's toolchain file) in its
# own environment; PowerShell doesn't. Without VCPKG_ROOT, vcpkg.cmake can still infer its root
# from its own path, but if CMakePresets.json's CMAKE_TOOLCHAIN_FILE points at a path that the
# stale cache doesn't agree with, the toolchain is silently dropped and zlib/zstd/libxml2 go missing.
# Resolution: -VcpkgRoot > $env:VCPKG_ROOT > built-in default > common Windows locations.
# IMPORTANT: the VS-bundled vcpkg (under Microsoft Visual Studio\<ver>\VC\vcpkg) is skipped —
# it ships empty, with no packages installed, so cmake fails with 'zlib not found'.
function Test-VcpkgUsable([string]$Path) {
    if (-not (Test-Path "$Path\scripts\buildsystems\vcpkg.cmake")) { return $false }
    # Skip the VS-bundled instance: it has vcpkg.cmake but no installed packages.
    if ($Path -match 'Microsoft Visual Studio\\.*\\VC\\vcpkg') { return $false }
    return $true
}
if (-not $VcpkgRoot -and $env:VCPKG_ROOT -and (Test-VcpkgUsable $env:VCPKG_ROOT)) {
    $VcpkgRoot = $env:VCPKG_ROOT
} elseif ($env:VCPKG_ROOT -and -not (Test-VcpkgUsable $env:VCPKG_ROOT)) {
    Write-Warning "`$env:VCPKG_ROOT points at '$env:VCPKG_ROOT' which looks like the VS-bundled vcpkg (empty, no packages installed). Ignoring it."
}
if (-not $VcpkgRoot) {
    foreach ($p in @(
        'C:\Amash\Programs\Environments\vcpkg',
        'C:\Amash\Programs\vcpkg',
        'C:\vcpkg',
        "${env:ProgramFiles}\vcpkg",
        "${env:ProgramFiles(x86)}\vcpkg",
        "$env:LocalAppData\Programs\vcpkg",
        "$env:USERPROFILE\vcpkg",
        "$env:USERPROFILE\source\vcpkg"
    )) {
        if ($p -and (Test-VcpkgUsable $p)) { $VcpkgRoot = $p; break }
    }
}
$VcpkgTriplet = 'x64-windows-static'
if ($VcpkgRoot) {
    if (-not (Test-Path "$VcpkgRoot\scripts\buildsystems\vcpkg.cmake")) {
        throw "-VcpkgRoot '$VcpkgRoot' doesn't contain scripts\buildsystems\vcpkg.cmake. Pass the vcpkg install root."
    }
    # Verify zlib + zstd are actually installed for the triplet, otherwise cmake fails with cryptic
    # 'Could NOT find ZLIB' messages. This catches the common 'wrong vcpkg instance' mistake early.
    $installedLib = "$VcpkgRoot\installed\$VcpkgTriplet\lib"
    $missingPkgs = @()
    if (-not ((Test-Path "$installedLib\zlib.lib") -or (Test-Path "$installedLib\zlibstatic.lib") -or (Test-Path "$installedLib\libzs.lib"))) { $missingPkgs += 'zlib' }
    if (-not ((Test-Path "$installedLib\zstd.lib") -or (Test-Path "$installedLib\zstd_static.lib"))) { $missingPkgs += 'zstd' }
    if ($missingPkgs.Count) {
        $installArgs = ($missingPkgs | ForEach-Object { "$_`:$VcpkgTriplet" }) -join ' '
        throw @"
vcpkg at '$VcpkgRoot' is missing these packages for the $VcpkgTriplet triplet: $($missingPkgs -join ', ').
Run:  cd '$VcpkgRoot'; .\vcpkg install $installArgs
Or point at the vcpkg where you already installed them:  .\BUILD.cmd -VcpkgRoot 'C:\your\real\vcpkg'
"@
    }
    [Environment]::SetEnvironmentVariable('VCPKG_ROOT', $VcpkgRoot, 'Process')
    Write-Host "vcpkg root: $VcpkgRoot  (triplet: $VcpkgTriplet)" -ForegroundColor Cyan
} else {
    Write-Warning @(
        "VCPKG_ROOT not set (or pointed at the empty VS-bundled vcpkg) and no usable vcpkg found in common locations."
        "Pass -VcpkgRoot 'C:\path\to\vcpkg' (the folder containing scripts\buildsystems\vcpkg.cmake, where you ran 'vcpkg install zlib:x64-windows-static zstd:x64-windows-static')."
    ) -join "`n"
}

# 2. Configure, build, install (once, shared by both packages)
if (-not $SkipBuild) {
    $configureArgs = @('--preset', 'x64-release')
    # Pass vcpkg's toolchain file and triplet explicitly so the build doesn't depend on whatever
    # CMakePresets.json happens to have (or what a stale cache remembers). -D flags override presets.
    if ($VcpkgRoot) {
        $toolchain = "$VcpkgRoot\scripts\buildsystems\vcpkg.cmake"
        $configureArgs += "-DCMAKE_TOOLCHAIN_FILE=$toolchain"
        $configureArgs += "-DVCPKG_TARGET_TRIPLET=$VcpkgTriplet"
    }
    # CMake drops -DCMAKE_TOOLCHAIN_FILE when it discards a stale cache mid-configure (compiler
    # "changed" from the preset's cl.exe to the full path) -> zlib/zstd/libxml2 "not found".
    # Deleting only the cache (not the objects) up front avoids that; ninja still skips up-to-date files.
    Remove-Item -Force -ErrorAction SilentlyContinue "$buildDir\CMakeCache.txt"
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue "$buildDir\CMakeFiles"
    & cmake @configureArgs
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