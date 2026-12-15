<#
 The only REAL "completely new Windows computer" test: boots Windows Sandbox (a throw-away clean Windows with no Visual Studio),
 trusts the dev certificate, installs the dev MSIX and builds + runs a program with the installed compiler.
 Needs the "Windows Sandbox" feature (Windows Pro/Enterprise):  Enable-WindowsOptionalFeature -Online -FeatureName Containers-DisposableClientVM
     powershell -ExecutionPolicy Bypass -File installer\test-msix-in-sandbox.ps1
 Result is written to installer\output\sandbox-result.txt when the sandbox run finishes.
#>
param([string]$Msix, [string]$Cli)
$ErrorActionPreference = 'Stop'
$out = "$PSScriptRoot\output"
if (-not $Cli)  { $Cli  = (Import-PowerShellDataFile "$PSScriptRoot\config\app.psd1").AppName.ToLower() }
if (-not $Msix) { $Msix = (Get-ChildItem "$out\*.msix" | Where-Object Name -notlike '*-store.msix' | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName }
if (-not $Msix -or -not (Test-Path $Msix)) { throw "No dev .msix in $out - run build-msix.ps1 first." }
$cer = (Get-ChildItem "$out\*-dev.cer" | Select-Object -First 1).FullName
if (-not $cer) { throw "No *-dev.cer in $out." }
Remove-Item "$out\sandbox-result.txt" -ErrorAction SilentlyContinue

@"
`$ErrorActionPreference = 'Continue'
Start-Transcript C:\pkg\sandbox-result.txt -Force | Out-Null
Import-Certificate -FilePath 'C:\pkg\$(Split-Path $cer -Leaf)' -CertStoreLocation Cert:\LocalMachine\TrustedPeople | Out-Null
Add-AppxPackage 'C:\pkg\$(Split-Path $Msix -Leaf)'
New-Item -ItemType Directory C:\t -Force | Out-Null; Set-Location C:\t
@'
import "math";
import "prelude";
fn main() -> Int
{
    print("hello from a clean machine");
    print(math.sqrt(16.0));
    return 0;
}
'@ | Set-Content main.byt -Encoding ascii
& "`$env:LOCALAPPDATA\Microsoft\WindowsApps\$Cli.exe" build main.byt -o main.exe
"build exit code: `$LASTEXITCODE"
& .\main.exe
"run exit code: `$LASTEXITCODE"
Stop-Transcript | Out-Null
"@ | Set-Content "$out\sandbox-run.ps1" -Encoding utf8

@"
<Configuration>
  <MappedFolders><MappedFolder><HostFolder>$out</HostFolder><SandboxFolder>C:\pkg</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder></MappedFolders>
  <LogonCommand><Command>powershell -ExecutionPolicy Bypass -File C:\pkg\sandbox-run.ps1</Command></LogonCommand>
</Configuration>
"@ | Set-Content "$out\clean-machine-test.wsb" -Encoding utf8

Write-Host "Starting Windows Sandbox. Read $out\sandbox-result.txt when it finishes (expect: build exit code: 0 / hello from a clean machine)."
Start-Process "$out\clean-machine-test.wsb"
