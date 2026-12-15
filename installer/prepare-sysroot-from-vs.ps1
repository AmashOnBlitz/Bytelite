# Copy the MSVC C++ standard library + CRT + Windows SDK from your installed Visual Studio into installer\sysroot,
# so the packaged compiler works on a machine that has NO Visual Studio.
#   -Slim   also drop the debug CRT libraries (*d.lib: libcmtd, msvcrtd, ...). Only useful if you never link a debug runtime.
# Delete installer\sysroot first if you want it regenerated (e.g. after a Visual Studio update).
param([switch]$Slim)
$ErrorActionPreference = 'Stop'
$out = "$PSScriptRoot\sysroot"
. "$PSScriptRoot\package-common.ps1"

# Find MSVC via vswhere. Newest VERSION (14.9 < 14.10, so sort as versions, not text) that really has the STL + x64 libs.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { throw "Visual Studio not found" }
$msvc = Get-ChildItem "$vs\VC\Tools\MSVC" -Directory |
        Where-Object { (Test-Path "$($_.FullName)\include\vector") -and (Test-Path "$($_.FullName)\lib\x64\libcmt.lib") } |
        Sort-Object { try { [version]$_.Name } catch { [version]'0.0' } } -Descending | Select-Object -First 1
if (-not $msvc) { throw "No complete MSVC toolset (include\vector + lib\x64\libcmt.lib) in $vs\VC\Tools\MSVC. Install 'MSVC v143 x64/x86 build tools'." }

# Find Windows SDK (newest version that has ucrt + um + shared headers and the x64 libs)
$kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
$ver = Get-ChildItem "$kits\Include" -Directory | Where-Object {
           (Test-Path "$($_.FullName)\ucrt") -and (Test-Path "$($_.FullName)\um") -and (Test-Path "$($_.FullName)\shared") -and
           (Test-Path "$kits\Lib\$($_.Name)\ucrt\x64") -and (Test-Path "$kits\Lib\$($_.Name)\um\x64")
       } | Sort-Object { try { [version]$_.Name } catch { [version]'0.0' } } -Descending | Select-Object -First 1
if (-not $ver) { throw "Windows 10/11 SDK not found in $kits (install the SDK with 'Desktop development with C++')." }
Write-Host "MSVC $($msvc.Name), SDK $($ver.Name)"

if (Test-Path $out) { Remove-Item -Recurse -Force $out -ErrorAction SilentlyContinue }

# Folders that are never used when compiling/linking a normal x64 desktop console program:
#   cliext            C++/CLI headers (clang cannot compile C++/CLI)
#   store uwp onecore enclave   UWP / OneCore / VBS-enclave flavours of the CRT libs
$crtLibSkip = @('/XD', 'store', 'uwp', 'onecore', 'enclave')
$crtIncSkip = @('/XD', 'cliext')
$slimSkip   = @()
if ($Slim) { $slimSkip = @('/XF', 'libcmtd.lib', 'libcpmtd.lib', 'libvcruntimed.lib', 'msvcrtd.lib', 'msvcprtd.lib', 'vcruntimed.lib', 'libconcrtd.lib') }

Invoke-Robocopy "$($msvc.FullName)\include"   "$out\crt\include"        $crtIncSkip
Invoke-Robocopy "$($msvc.FullName)\lib\x64"   "$out\crt\lib\x86_64"     ($crtLibSkip + $slimSkip)
Invoke-Robocopy "$kits\Include\$($ver.Name)\ucrt"   "$out\sdk\include\ucrt"
Invoke-Robocopy "$kits\Include\$($ver.Name)\um"     "$out\sdk\include\um"
Invoke-Robocopy "$kits\Include\$($ver.Name)\shared" "$out\sdk\include\shared"
Invoke-Robocopy "$kits\Lib\$($ver.Name)\ucrt\x64"   "$out\sdk\lib\ucrt\x86_64"
Invoke-Robocopy "$kits\Lib\$($ver.Name)\um\x64"     "$out\sdk\lib\um\x86_64"

try { Assert-Sysroot $out } catch { Remove-Item -Recurse -Force $out -ErrorAction SilentlyContinue; throw }
$mb = (Get-ChildItem $out -Recurse -File | Measure-Object Length -Sum).Sum / 1MB
Write-Host ("sysroot ready: {0}  ({1:N0} MB)" -f $out, $mb) -ForegroundColor Green
