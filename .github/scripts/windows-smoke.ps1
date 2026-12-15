<#
 Shared smoke test for an INSTALLED Bytevite on Windows (Inno or MSIX).
   1. static check : the exe must not import the VC++ redistributable DLLs or anything that is not a Windows system DLL
   2. runtime check: with a scrubbed environment (no INCLUDE/LIB/VS, minimal PATH, BYTEVITE_BUNDLED_ONLY=1) it must
                     --version, --selftest, compile two dummy programs and run them
   3. the programs it produces must not need the VC++ redistributable either
 The GitHub runner HAS Visual Studio, so everything is done to make sure the test cannot pass because of it.
#>
param(
    [Parameter(Mandatory)][string]$Exe,      # what to execute (for MSIX this is the execution alias)
    [string]$ScanExe,                        # real file to scan for imports (defaults to $Exe)
    [Parameter(Mandatory)][string]$Label
)
$ErrorActionPreference = 'Stop'
if (-not $ScanExe) { $ScanExe = $Exe }

function Summary([string]$t) { if ($env:GITHUB_STEP_SUMMARY) { Add-Content $env:GITHUB_STEP_SUMMARY $t } }

# ---------- 1. imports ----------
function Find-Dumpbin {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -property installationPath
    $d = Get-ChildItem "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
    if (-not $d) { throw "dumpbin.exe not found on the runner" }
    $d.FullName
}
$script:dumpbin = Find-Dumpbin
$redist = '^(vcruntime140|msvcp140|concrt140|vcomp140|vccorlib140|msvcr\d+|msvcp\d+|mfc\d+)\w*\.dll$'

function Assert-Imports([string]$File, [string]$What) {
    $dlls = & $script:dumpbin /nologo /dependents $File |
        ForEach-Object { if ($_ -match '^\s+(\S+\.dll)\s*$') { $matches[1] } } | Sort-Object -Unique
    if (-not $dlls) { throw "Could not read imports of $File" }
    Write-Host "Imports of ${What}: $($dlls -join ', ')"
    $dir = Split-Path $File -Parent
    $bad = @()
    foreach ($d in $dlls) {
        if ($d -match '^(api-ms-win-|ext-ms-win-)') { continue }               # API sets: part of Windows
        if (Test-Path (Join-Path $dir $d)) { continue }                         # shipped next to the exe
        if ($d -match $redist) { $bad += "$d  (VC++ redistributable - NOT part of a fresh Windows)"; continue }
        if (-not (Test-Path "$env:SystemRoot\System32\$d")) { $bad += "$d  (not found anywhere)" }
    }
    if ($bad) { throw "$What has runtime dependencies that a clean machine will not have:`n  " + ($bad -join "`n  ") }
}

# ---------- 2. scrubbed execution ----------
function Invoke-Scrubbed([string]$File, [string[]]$Arguments, [string]$WorkDir, [int]$TimeoutSec = 240) {
    $psi = [System.Diagnostics.ProcessStartInfo]::new($File)
    foreach ($a in $Arguments) { $psi.ArgumentList.Add($a) }
    $psi.WorkingDirectory = $WorkDir
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.Environment.Clear()
    $win = $env:SystemRoot
    $psi.Environment['SystemRoot'] = $win
    $psi.Environment['windir']     = $win
    $psi.Environment['ComSpec']    = "$win\System32\cmd.exe"
    $psi.Environment['PATH']       = "$win\System32;$win"
    $psi.Environment['TEMP']       = $env:TEMP
    $psi.Environment['TMP']        = $env:TEMP
    $psi.Environment['LOCALAPPDATA'] = $env:LOCALAPPDATA
    $psi.Environment['USERPROFILE']  = $env:USERPROFILE
    $psi.Environment['BYTEVITE_BUNDLED_ONLY'] = '1'    # ignore Visual Studio headers: use ONLY the bundled sysroot
    $p = [System.Diagnostics.Process]::Start($psi)
    $so = $p.StandardOutput.ReadToEndAsync(); $se = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit($TimeoutSec * 1000)) { $p.Kill($true); throw "Timed out after ${TimeoutSec}s: $File $($Arguments -join ' ')" }
    [pscustomobject]@{ ExitCode = $p.ExitCode; Out = $so.Result; Err = $se.Result }
}

function Assert-Ok($r, [string]$What) {
    if ($r.ExitCode -ne 0) { throw "$What failed (exit $($r.ExitCode))`n--- stdout ---`n$($r.Out)`n--- stderr ---`n$($r.Err)" }
}

# ---------- run ----------
Write-Host "::group::[$Label] static import check"
Assert-Imports $ScanExe "$Label bytevite.exe"
Write-Host "::endgroup::"

$tmpRoot = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else { $env:TEMP }
$work = Join-Path $tmpRoot ("smoke-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory $work | Out-Null

# dummy program 1: language core only (same shape as tests/installation/smoke-test.byt)
$p1 = @'
fn main() -> Int
{
    print("Hello from the smoke test");
    var result: Int = 10 + 20;
    print("10 + 20 = ${result}");
    return 0;
}
'@
# dummy program 2: standard library imports (the part that needs the bundled headers/libs)
$p2 = @'
import "math";
import "prelude";

fn main() -> Int
{
    var s = "hello";
    print(s + " world");
    print(math.sqrt(9.0));
    print(toString(42));
    return 0;
}
'@
[IO.File]::WriteAllText("$work\smoke1.byt", $p1, [Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText("$work\smoke2.byt", $p2, [Text.UTF8Encoding]::new($false))

Write-Host "::group::[$Label] --version / --selftest"
$r = Invoke-Scrubbed $Exe @('--version') $work;  Assert-Ok $r '--version';  Write-Host $r.Out
$r = Invoke-Scrubbed $Exe @('--selftest') $work; Assert-Ok $r '--selftest'; Write-Host ($r.Out -split "`n" | Select-Object -Last 5)
Write-Host "::endgroup::"

$cases = @(
    @{ Src = 'smoke1'; Expect = 'Hello from the smoke test'; Expect2 = '10 \+ 20 = 30' },
    @{ Src = 'smoke2'; Expect = 'hello world';               Expect2 = '42' }
)
foreach ($c in $cases) {
    Write-Host "::group::[$Label] build + run $($c.Src).byt"
    $out = "$work\$($c.Src).exe"
    $b = Invoke-Scrubbed $Exe @('build', "$work\$($c.Src).byt", '-o', $out) $work
    Assert-Ok $b "build $($c.Src).byt"
    if (-not (Test-Path $out)) { throw "Compiler exited 0 but produced no $out`n$($b.Out)`n$($b.Err)" }
    Assert-Imports $out "$Label $($c.Src).exe (program built by the compiler)"
    $run = Invoke-Scrubbed $out @() $work 30
    Assert-Ok $run "run $($c.Src).exe"
    foreach ($e in $c.Expect, $c.Expect2) {
        if ($run.Out -notmatch $e) { throw "$($c.Src).exe output did not match '$e':`n$($run.Out)" }
    }
    Write-Host $run.Out
    Write-Host "::endgroup::"
}
# negative control: a broken program MUST fail to compile, otherwise "build succeeded" above proves nothing
Write-Host "::group::[$Label] negative control (invalid program must be rejected)"
[IO.File]::WriteAllText("$work\bad.byt", 'fn main() -> Int { return ; ; ) }', [Text.UTF8Encoding]::new($false))
$bad = Invoke-Scrubbed $Exe @('build', "$work\bad.byt", '-o', "$work\bad.exe") $work
if ($bad.ExitCode -eq 0 -or (Test-Path "$work\bad.exe")) { throw "Compiler accepted an invalid program - the smoke test is not trustworthy" }
Write-Host "Rejected as expected (exit $($bad.ExitCode))"
Write-Host "::endgroup::"

Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
Summary "- **$Label**: no VC++ redistributable imports, compiled and ran 2 dummy programs in a scrubbed environment"
Write-Host "[$Label] PASS" -ForegroundColor Green