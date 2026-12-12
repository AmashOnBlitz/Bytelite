# Builds installer\sysroot with the MSVC CRT + Windows SDK (via xwin). Retries if antivirus locks files.
$ErrorActionPreference = 'Stop'
if (-not (Get-Command xwin -ErrorAction SilentlyContinue)) {
    cargo install xwin --locked
    if ($LASTEXITCODE) { throw "xwin install failed" }
}
$out   = "$PSScriptRoot\sysroot"
$cache = "$PSScriptRoot\.xwin-cache"
$ok = $false
for ($try = 1; $try -le 3 -and -not $ok; $try++) {
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }   # clear half-finished copy
    Write-Host "xwin splat attempt $try of 3..."
    xwin --accept-license --arch x86_64 --cache-dir $cache splat --output $out
    if ($LASTEXITCODE -eq 0 -and (Test-Path "$out\crt\include\cliext\xhash")) { $ok = $true }
    else { Write-Warning "attempt $try failed (usually antivirus locking files); retrying..."; Start-Sleep 5 }
}
if (-not $ok) {
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    throw "xwin failed 3 times. Add an antivirus exclusion for '$PSScriptRoot' and run again."
}
Write-Host "sysroot ready: $out" -ForegroundColor Green
