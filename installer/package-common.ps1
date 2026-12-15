# Shared helpers for build-msix.ps1 / build-portable.ps1 / build-installer.ps1.  Dot-source it:  . "$PSScriptRoot\package-common.ps1"
#
#  Copy-Payload         stage bin\ lib\ share\ + sysroot, fail loudly if robocopy fails
#  Optimize-Payload     remove files that are provably never used by the compiler (staged COPY only, never your LLVM/VS)
#  Assert-Payload       check every file a machine WITHOUT Visual Studio needs is really in the package
#  Test-PayloadBuild    compile + run a real program from the staged layout with a scrubbed environment

function Invoke-Robocopy([string]$Src, [string]$Dst, [string[]]$Extra = @()) {
    if (-not (Test-Path -LiteralPath $Src)) { throw "Missing folder: $Src" }
    robocopy $Src $Dst /E /NFL /NDL /NJH /NJS /NP @Extra | Out-Null
    # robocopy: 0-7 = success (files copied / extra files / ...), 8+ = at least one failure
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE): $Src -> $Dst" }
    $global:LASTEXITCODE = 0
}

# The product folder name under share\ ("bytevite", or "bytevite" after the rename) - taken from what was installed,
# so none of these checks has to be edited by hand when the product is renamed.
function Get-ShareName([string]$Root) {
    $d = Get-ChildItem (Join-Path $Root 'share') -Directory | Where-Object { Test-Path (Join-Path $_.FullName 'include') } | Select-Object -First 1
    if (-not $d) { throw "No share\<name>\include folder under $Root" }
    return $d.Name
}

function Copy-Payload([string]$Inst, [string]$Sysroot, [string]$Stage) {
    foreach ($d in 'bin', 'lib', 'share') { Invoke-Robocopy (Join-Path $Inst $d) (Join-Path $Stage $d) }
    $name = Get-ShareName $Stage
    Invoke-Robocopy $Sysroot (Join-Path $Stage "share\$name\sysroot")
}

# Only things that no code path of the in-process compiler can touch. Runs on the STAGED copy.
function Optimize-Payload([string]$Stage) {
    $name = Get-ShareName $Stage
    $res  = Join-Path $Stage "share\$name\clang-resource"
    $before = (Get-ChildItem $Stage -Recurse -File | Measure-Object Length -Sum).Sum
    if (Test-Path $res) {
        # Sanitizer / profiling / fuzzer runtimes: only linked when -fsanitize / -fprofile-* are used. Bytevite never passes them.
        # clang_rt.builtins* is KEPT.
        $lib = Join-Path $res 'lib'
        if (Test-Path $lib) {
            Get-ChildItem $lib -Recurse -File | Where-Object { $_.Name -notmatch '^clang_rt\.builtins' } | Remove-Item -Force
            Get-ChildItem $lib -Recurse -Directory | Sort-Object { $_.FullName.Length } -Descending |
                Where-Object { -not (Get-ChildItem $_.FullName -Force) } | Remove-Item -Force
        }
        # Sanitizer ignore lists: read only by -fsanitize.
        Remove-Item (Join-Path $res 'share') -Recurse -Force -ErrorAction SilentlyContinue
        # Wrapper / runtime header dirs for CUDA, OpenMP, HLSL, PowerPC, llvm-libc, sanitizers, fuzzer, profile, xray, orc:
        # only reachable through -x cuda / -fopenmp / those tools. Normal C++ headers (stdarg.h, intrin.h, immintrin.h ...) are KEPT.
        foreach ($d in 'cuda_wrappers', 'openmp_wrappers', 'hlsl', 'ppc_wrappers', 'llvm_libc_wrappers', 'sanitizer', 'fuzzer', 'profile', 'xray', 'orc') {
            Remove-Item (Join-Path $res "include\$d") -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    $after = (Get-ChildItem $Stage -Recurse -File | Measure-Object Length -Sum).Sum
    Write-Host ("Optimize-Payload: {0:N0} MB -> {1:N0} MB" -f ($before / 1MB), ($after / 1MB))
}

# The MSVC STL + CRT + Windows SDK pieces a machine with NO Visual Studio needs (paths relative to the sysroot folder).
function Assert-Sysroot([string]$Dir) {
    $need = @(
        # C++ standard library (MSVC STL) - the exact failure: "'string' file not found"
        'crt\include\string', 'crt\include\vector', 'crt\include\cmath', 'crt\include\cstdint',
        'crt\include\algorithm', 'crt\include\random', 'crt\include\memory', 'crt\include\vcruntime.h',
        # C runtime + Windows SDK headers
        'sdk\include\ucrt\stdio.h', 'sdk\include\ucrt\stdlib.h', 'sdk\include\ucrt\math.h',
        'sdk\include\um\windows.h', 'sdk\include\shared\winapifamily.h',
        # Libraries the linker needs
        'crt\lib\x86_64\libcmt.lib', 'crt\lib\x86_64\libcpmt.lib', 'crt\lib\x86_64\libvcruntime.lib',
        'crt\lib\x86_64\oldnames.lib', 'sdk\lib\ucrt\x86_64\libucrt.lib',
        'sdk\lib\um\x86_64\kernel32.lib', 'sdk\lib\um\x86_64\user32.lib', 'sdk\lib\um\x86_64\advapi32.lib'
    )
    $missing = @($need | Where-Object { -not (Test-Path -LiteralPath (Join-Path $Dir $_)) })
    if ($missing.Count) { throw ("Sysroot '$Dir' is incomplete, missing:`n  " + ($missing -join "`n  ") + "`nRe-run prepare-sysroot-from-vs.ps1 (delete installer\sysroot first).") }
    Write-Host "Assert-Sysroot: all $($need.Count) required entries present." -ForegroundColor Green
}

# Everything the installed package needs on a fresh machine. Wildcards keep it working after the rename.
function Assert-Payload([string]$Stage) {
    $name = Get-ShareName $Stage
    Assert-Sysroot (Join-Path $Stage "share\$name\sysroot")
    $need = @(
        'bin\*.exe', 'lib\*_runtime.lib',
        "share\$name\include\backend\runtime\Runtime.h",
        "share\$name\include\runtime\NativeRegistry.h",
        "share\$name\include\runtime\Value.h",
        "share\$name\clang-resource\include\stdarg.h"
    )
    $missing = @($need | Where-Object { -not (Get-ChildItem -Path (Join-Path $Stage $_) -ErrorAction SilentlyContinue) })
    if ($missing.Count) { throw ("Package is missing required files:`n  " + ($missing -join "`n  ")) }
    Write-Host "Assert-Payload: compiler, runtime, headers and clang resources present." -ForegroundColor Green
}

# Run a program with an environment like a fresh machine: no INCLUDE / LIB / VS variables, minimal PATH.
function Invoke-Scrubbed([string]$Exe, [string[]]$Arguments, [string]$WorkDir, [int]$TimeoutSec = 180) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = ($Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' '
    $psi.WorkingDirectory = $WorkDir
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.EnvironmentVariables.Clear()
    $win = $env:SystemRoot
    $psi.EnvironmentVariables['SystemRoot'] = $win
    $psi.EnvironmentVariables['windir']     = $win
    $psi.EnvironmentVariables['ComSpec']    = "$win\System32\cmd.exe"
    $psi.EnvironmentVariables['PATH']       = "$win\System32;$win"
    $psi.EnvironmentVariables['TEMP']       = $env:TEMP
    $psi.EnvironmentVariables['TMP']        = $env:TEMP
    # Strict mode of the compiler: ignore any Visual Studio / %INCLUDE% headers and use ONLY the bundled sysroot,
    # so this test cannot pass just because the build machine happens to have Visual Studio.
    $psi.EnvironmentVariables['BYTEVITE_BUNDLED_ONLY'] = '1'
    $p = [System.Diagnostics.Process]::Start($psi)
    $so = $p.StandardOutput.ReadToEndAsync(); $se = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit($TimeoutSec * 1000)) { $p.Kill(); throw "Timed out after ${TimeoutSec}s: $Exe $($psi.Arguments)" }
    [pscustomobject]@{ ExitCode = $p.ExitCode; Out = $so.Result; Err = $se.Result }
}

# The real test: build and run a program from the staged files, exactly what the user does after installing.
# This is what --version cannot tell you.
function Test-PayloadBuild([string]$Stage) {
    $exe = (Get-ChildItem (Join-Path $Stage 'bin\*.exe') | Select-Object -First 1).FullName
    $dir = Join-Path ([IO.Path]::GetTempPath()) ("payload-test-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory $dir | Out-Null
    try {
        $src = @'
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
        [IO.File]::WriteAllText("$dir\main.byt", $src, (New-Object Text.UTF8Encoding($false)))
        $b = Invoke-Scrubbed $exe @('build', 'main.byt', '-o', 'main.exe') $dir
        if ($b.ExitCode -ne 0 -or -not (Test-Path "$dir\main.exe")) {
            throw "Staged compiler could not build a program (exit $($b.ExitCode)).`n$($b.Out)`n$($b.Err)"
        }
        $r = Invoke-Scrubbed "$dir\main.exe" @() $dir 30
        if ($r.ExitCode -ne 0 -or $r.Out -notmatch 'hello world') {
            throw "Built program misbehaved (exit $($r.ExitCode)): $($r.Out) $($r.Err)"
        }
        Write-Host "Test-PayloadBuild: compiled + ran a program with a scrubbed environment." -ForegroundColor Green
    } finally { Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue }
}
