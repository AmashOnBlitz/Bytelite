# Easy way: copy the MSVC CRT + Windows SDK from your installed Visual Studio into installer\sysroot.
$ErrorActionPreference = 'Stop'
$out = "$PSScriptRoot\sysroot"

# Find MSVC (newest version) via vswhere
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { throw "Visual Studio not found" }
$msvc = Get-ChildItem "$vs\VC\Tools\MSVC" -Directory | Sort-Object Name -Descending | Select-Object -First 1
if (-not $msvc) { throw "MSVC tools not found in $vs" }

# Find Windows SDK (newest version that has ucrt headers + libs)
$kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
$ver = Get-ChildItem "$kits\Include" -Directory | Where-Object { (Test-Path "$($_.FullName)\ucrt") -and (Test-Path "$kits\Lib\$($_.Name)\ucrt\x64") } |
       Sort-Object Name -Descending | Select-Object -First 1
if (-not $ver) { throw "Windows 10/11 SDK not found in $kits" }
Write-Host "MSVC $($msvc.Name), SDK $($ver.Name)"

if (Test-Path $out) { Remove-Item -Recurse -Force $out -ErrorAction SilentlyContinue }

function Copy-Dir($src, $dst) {
    robocopy $src $dst /E /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "copy failed: $src" }
    $global:LASTEXITCODE = 0
}
Copy-Dir "$($msvc.FullName)\include"   "$out\crt\include"
Copy-Dir "$($msvc.FullName)\lib\x64"   "$out\crt\lib\x86_64"
Copy-Dir "$kits\Include\$($ver.Name)\ucrt"   "$out\sdk\include\ucrt"
Copy-Dir "$kits\Include\$($ver.Name)\um"     "$out\sdk\include\um"
Copy-Dir "$kits\Include\$($ver.Name)\shared" "$out\sdk\include\shared"
Copy-Dir "$kits\Lib\$($ver.Name)\ucrt\x64"   "$out\sdk\lib\ucrt\x86_64"
Copy-Dir "$kits\Lib\$($ver.Name)\um\x64"     "$out\sdk\lib\um\x86_64"

if (-not (Test-Path "$out\crt\include\cliext\xhash") -and -not (Test-Path "$out\crt\include\vector")) { throw "sysroot incomplete" }
Write-Host "sysroot ready: $out" -ForegroundColor Green
