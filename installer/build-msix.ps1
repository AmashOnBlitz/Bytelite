<#
 Builds Bytevite (Release x64), bundles the toolchain sysroot, and packs an MSIX.
 Lives in <repo>\installer\. Settings live in installer\config\ (app.psd1, dev.psd1, store.psd1).

   Dev   (default)  signs with a self-signed Bytevite-dev.pfx  -> installable locally
       powershell -ExecutionPolicy Bypass -File installer\build-msix.ps1
   Store (-Store)   NO signing, NO pfx; identity comes from config\store.psd1 (Partner Center)
                    -> upload the .msix in Partner Center; Microsoft signs it. Not installable locally.
       powershell -ExecutionPolicy Bypass -File installer\build-msix.ps1 -Store

 Options:
   -SkipBuild              reuse the existing install dir (out\windows\install\x64-release)
   -Store                  Microsoft Store package (see above)
   -PfxPath / -PfxPassword (Dev only) sign with your own cert instead of the self-signed one; the manifest
                           Publisher is then read from that cert so the two always match
#>
param(
    [switch]$SkipBuild,
    [switch]$Store,
    [string]$PfxPath,
    [string]$PfxPassword
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
. "$here\package-common.ps1"
$root = Split-Path $here -Parent
Set-Location $root
$out = "$here\output"
New-Item -ItemType Directory -Force $out | Out-Null

# ---- Config -------------------------------------------------------------------------------------
$app   = Import-PowerShellDataFile "$here\config\app.psd1"
$mode  = if ($Store) { 'Store' } else { 'Dev' }
$parts = @($app.Version.Split('.'))
while ($parts.Count -lt 4) { $parts += '0' }
$Version = ($parts[0..3]) -join '.'
Write-Host "MSIX mode: $mode   version: $Version"

if ($Store) {
    $cfg = Import-PowerShellDataFile "$here\config\store.psd1"
    foreach ($k in 'IdentityName', 'Publisher', 'PublisherDisplayName', 'DisplayName') {
        if ([string]::IsNullOrWhiteSpace($cfg[$k])) {
            throw "config\store.psd1: '$k' is empty. Copy it from Partner Center > Product management > Product identity."
        }
    }
    if ($cfg.Publisher -notmatch '^CN=') { throw "config\store.psd1: Publisher must be the exact 'CN=...' value from Partner Center." }
    if ($Version.Split('.')[3] -ne '0')  { throw "The Store requires the 4th version number to be 0 (got $Version). Fix Version in config\app.psd1." }
    if ($PfxPath) { Write-Host "Ignoring -PfxPath: Store packages are not signed locally." -ForegroundColor Yellow }
    $identity         = $cfg.IdentityName
    $publisher        = $cfg.Publisher
    $publisherDisplay = $cfg.PublisherDisplayName
    $displayName      = $cfg.DisplayName
    # The Store rejects "headless" apps (AppListEntry="none") unless Microsoft granted the HeadlessAppBypass waiver.
    $listEntry = if ($cfg.ContainsKey('HeadlessAppBypass') -and $cfg.HeadlessAppBypass) { 'none' } else { 'default' }
} else {
    $cfg = Import-PowerShellDataFile "$here\config\dev.psd1"
    if (-not $PfxPassword) { $PfxPassword = $cfg.PfxPassword }
    $identity         = $cfg.IdentityName
    $publisherDisplay = $app.Publisher
    $displayName      = $app.AppName
    $listEntry        = 'none'
    # $publisher is taken from the signing certificate below
}

# ---- 0. Guard: the Backend.cpp patch must be applied or the packaged compiler won't be standalone --
if (-not (Select-String -Path "$root\src\backend\Backend.cpp" -Pattern 'ApplyBundledSysroot' -Quiet)) {
    throw "Apply installer\Backend.cpp.patch.txt to src\backend\Backend.cpp first."
}

# ---- 1. Load the MSVC environment if cl.exe isn't on PATH (needed for the build only) ---------------
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -property installationPath
    if (-not $vs) { throw "Visual Studio / Build Tools not found (needed to BUILD, not to run)." }
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
    }
}

# ---- 2. Configure, build, install ------------------------------------------------------------------
$inst = "$root\out\windows\install\x64-release"
if (-not $SkipBuild) {
    cmake --preset x64-release;                              if ($LASTEXITCODE) { throw "configure failed" }
    cmake --build "$root\out\windows\build\x64-release";     if ($LASTEXITCODE) { throw "build failed" }
    cmake --install "$root\out\windows\build\x64-release";   if ($LASTEXITCODE) { throw "install failed" }
}
if (-not (Test-Path "$inst\bin\bytevite.exe")) { throw "bytevite.exe missing from install dir" }

# ---- 3. Sysroot (one-time) -------------------------------------------------------------------------
if (-not (Test-Path "$here\sysroot\crt\include\vector")) { & "$here\prepare-sysroot-from-vs.ps1" }

# ---- 4. Windows SDK tools (signtool only needed for Dev) -------------------------------------------
function Find-SdkTool($name) {
    $f = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\$name" -ErrorAction SilentlyContinue |
         Sort-Object { try { [version]$_.Directory.Parent.Name } catch { [version]'0.0' } } -Descending | Select-Object -First 1
    if ($f) { return $f.FullName }
    $c = Get-Command $name -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    throw "$name not found. Install the Windows 10/11 SDK (Signing Tools + MSIX Packaging Tools)."
}
$makeappx = Find-SdkTool 'makeappx.exe'
if (-not $Store) { $signtool = Find-SdkTool 'signtool.exe' }

# ---- 5. Dev only: signing certificate (Publisher in the manifest MUST equal the cert subject) -------
if (-not $Store) {
    if (-not $PfxPath) {
        $PfxPath = "$out\Bytevite-dev.pfx"
        if (Test-Path $PfxPath) {
            $old = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($PfxPath, $PfxPassword)
            if ($old.Subject -ne $cfg.Subject) {
                Write-Host "Dev cert subject '$($old.Subject)' != '$($cfg.Subject)' - regenerating (re-trust the new .cer)"
                Remove-Item $PfxPath, "$out\Bytevite-dev.cer" -ErrorAction SilentlyContinue
            }
            $old.Dispose()
        }
        if (-not (Test-Path $PfxPath)) {
            $cert = New-SelfSignedCertificate -Type Custom -Subject $cfg.Subject -KeyUsage DigitalSignature `
                -FriendlyName 'Bytevite dev signing' -CertStoreLocation 'Cert:\CurrentUser\My' `
                -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}')
            $sec = ConvertTo-SecureString $PfxPassword -AsPlainText -Force
            Export-PfxCertificate -Cert $cert -FilePath $PfxPath -Password $sec | Out-Null
            Export-Certificate -Cert $cert -FilePath "$out\Bytevite-dev.cer" | Out-Null
            Remove-Item "Cert:\CurrentUser\My\$($cert.Thumbprint)"
        }
    }
    $flags = [System.Security.Cryptography.X509Certificates.X509KeyStorageFlags]::EphemeralKeySet
    $pfx = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($PfxPath, $PfxPassword, $flags)
    $publisher = $pfx.Subject
}
Write-Host "Identity:  $identity"
Write-Host "Publisher: $publisher"

# ---- 6. Stage the package layout: bin\ lib\ share\ (+ sysroot) - same layout the Inno installer uses --
$stage = "$out\msix-stage-$($mode.ToLower())"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force "$stage\Assets" | Out-Null
Copy-Payload $inst "$here\sysroot" $stage      # bin\ lib\ share\ + sysroot (fails if any copy fails)
Optimize-Payload $stage                           # drops only sanitizer/CUDA/OpenMP leftovers from the staged copy
Assert-Payload $stage                             # STL, CRT, SDK headers + libs are really in there
Copy-Item "$here\LICENSE" $stage

# ---- 7. Logo assets generated from the existing .ico files -----------------------------------------
Add-Type -AssemblyName System.Drawing
# System.Drawing.Icon.ToBitmap() throws on .ico files whose large frames are PNG-compressed,
# so read the ICO directory ourselves and take the biggest frame.
function Get-IcoBitmap($path) {
    $bytes = [System.IO.File]::ReadAllBytes($path)
    $count = [BitConverter]::ToUInt16($bytes, 4)
    $best = $null
    for ($i = 0; $i -lt $count; $i++) {
        $o = 6 + 16 * $i
        $w = if ($bytes[$o] -eq 0) { 256 } else { [int]$bytes[$o] }
        $bpp = [BitConverter]::ToUInt16($bytes, $o + 6)
        if (-not $best -or $w -gt $best.W -or ($w -eq $best.W -and $bpp -gt $best.Bpp)) {
            $best = @{ W = $w; Bpp = $bpp; O = $o
                       Size = [BitConverter]::ToUInt32($bytes, $o + 8); Off = [BitConverter]::ToUInt32($bytes, $o + 12) }
        }
    }
    if (-not $best) { throw "No images found in $path" }
    $data = [byte[]]$bytes[$best.Off..($best.Off + $best.Size - 1)]
    $isPng = ($data[0] -eq 0x89 -and $data[1] -eq 0x50 -and $data[2] -eq 0x4E -and $data[3] -eq 0x47)
    if ($isPng) {
        $ms  = New-Object System.IO.MemoryStream(, $data)
        $img = [System.Drawing.Image]::FromStream($ms)
        $bmp = New-Object System.Drawing.Bitmap($img)   # detach from the stream
        $img.Dispose(); $ms.Dispose()
        return $bmp
    }
    # Classic DIB frame: wrap it in a one-image .ico and let System.Drawing decode it
    $ms = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter($ms)
    $bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]1)
    $bw.Write([byte[]]$bytes[$best.O..($best.O + 11)])
    $bw.Write([uint32]22)
    $bw.Write($data)
    $bw.Flush(); $ms.Position = 0
    $icon = New-Object System.Drawing.Icon($ms)
    $bmp  = New-Object System.Drawing.Bitmap($icon.ToBitmap())
    $icon.Dispose(); $ms.Dispose()
    return $bmp
}
function New-Png($ico, $size, $dest) {
    $src = Get-IcoBitmap $ico
    $bmp = New-Object System.Drawing.Bitmap($size, $size)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = 'HighQualityBicubic'; $g.SmoothingMode = 'HighQuality'
    $g.PixelOffsetMode = 'HighQuality'
    $g.DrawImage($src, 0, 0, $size, $size)
    $bmp.Save($dest, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose(); $src.Dispose()
}
$logo = "$root\Icons\bytevite_logo.ico"
$file = "$root\Icons\byteviteFile.ico"
New-Png $logo 50  "$stage\Assets\StoreLogo.png"
New-Png $logo 44  "$stage\Assets\Square44x44Logo.png"
New-Png $logo 150 "$stage\Assets\Square150x150Logo.png"
New-Png $file 256 "$stage\Assets\FileIcon.png"

# ---- 8. Manifest (embedded template; @TOKENS@ are filled in below) ---------------------------------
$manifestTemplate = @'
<?xml version="1.0" encoding="utf-8"?>
<Package
  xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10"
  xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10"
  xmlns:uap2="http://schemas.microsoft.com/appx/manifest/uap/windows10/2"
  xmlns:uap3="http://schemas.microsoft.com/appx/manifest/uap/windows10/3"
  xmlns:desktop="http://schemas.microsoft.com/appx/manifest/desktop/windows10"
  xmlns:rescap="http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities"
  IgnorableNamespaces="uap uap2 uap3 desktop rescap">

  <Identity Name="@IDENTITY@"
            Publisher="@PUBLISHER@"
            Version="@VERSION@"
            ProcessorArchitecture="x64" />

  <Properties>
    <DisplayName>@DISPLAYNAME@</DisplayName>
    <PublisherDisplayName>@PUBLISHERDISPLAY@</PublisherDisplayName>
    <Logo>Assets\StoreLogo.png</Logo>
  </Properties>

  <Dependencies>
    <TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0" MaxVersionTested="10.0.22631.0" />
  </Dependencies>

  <Resources>
    <Resource Language="en-us" />
  </Resources>

  <Applications>
    <Application Id="Bytevite" Executable="bin\bytevite.exe" EntryPoint="Windows.FullTrustApplication">
      <uap:VisualElements
        DisplayName="@DISPLAYNAME@"
        Description="@DESCRIPTION@"
        BackgroundColor="transparent"
        AppListEntry="@APPLISTENTRY@"
        Square150x150Logo="Assets\Square150x150Logo.png"
        Square44x44Logo="Assets\Square44x44Logo.png" />

      <Extensions>
        <!-- Replaces the Inno "addpath" task: `bytevite` works in cmd / PowerShell / any terminal. -->
        <uap3:Extension Category="windows.appExecutionAlias"
                        Executable="bin\bytevite.exe"
                        EntryPoint="Windows.FullTrustApplication">
          <uap3:AppExecutionAlias>
            <desktop:ExecutionAlias Alias="bytevite.exe" />
          </uap3:AppExecutionAlias>
        </uap3:Extension>

        <!-- Replaces the Inno "assoc" task: .byt icon + "Build with Bytevite" right-click verb. -->
        <uap3:Extension Category="windows.fileTypeAssociation">
          <uap3:FileTypeAssociation Name="bytevite" Parameters='build "%1"'>
            <uap:DisplayName>Bytevite Source File</uap:DisplayName>
            <uap:Logo>Assets\FileIcon.png</uap:Logo>
            <uap:SupportedFileTypes>
              <uap:FileType>.byt</uap:FileType>
            </uap:SupportedFileTypes>
            <uap2:SupportedVerbs>
              <uap3:Verb Id="build" Parameters='build "%1"'>Build with Bytevite</uap3:Verb>
            </uap2:SupportedVerbs>
          </uap3:FileTypeAssociation>
        </uap3:Extension>
      </Extensions>
    </Application>
  </Applications>

  <Capabilities>
    <rescap:Capability Name="runFullTrust" />
  </Capabilities>
</Package>
'@
function Esc($s) { [System.Security.SecurityElement]::Escape($s) }
$manifest = $manifestTemplate.
    Replace('@IDENTITY@',         (Esc $identity)).
    Replace('@PUBLISHER@',        (Esc $publisher)).
    Replace('@VERSION@',          $Version).
    Replace('@APPLISTENTRY@',     $listEntry).
    Replace('@DISPLAYNAME@',      (Esc $displayName)).
    Replace('@PUBLISHERDISPLAY@', (Esc $publisherDisplay)).
    Replace('@DESCRIPTION@',      (Esc $app.Description))
[System.IO.File]::WriteAllText("$stage\AppxManifest.xml", $manifest, (New-Object System.Text.UTF8Encoding($false)))

# ---- 9. Smoke test the staged layout ---------------------------------------------------------------
$stagedExe = (Get-ChildItem "$stage\bin\*.exe" | Select-Object -First 1).FullName
& $stagedExe --version
if ($LASTEXITCODE) { throw "staged compiler failed to run" }
# --version proves nothing about the headers. Build AND run a real program with a clean environment:
Test-PayloadBuild $stage

# ---- 10. Pack (+ sign for Dev only) ----------------------------------------------------------------
$suffix = if ($Store) { '-store' } else { '' }
$msix = "$out\$($app.AppName)-$Version-x64$suffix.msix"
if (Test-Path $msix) { Remove-Item $msix }
& $makeappx pack /d $stage /p $msix /o
if ($LASTEXITCODE) { throw "makeappx failed" }

# Read the manifest back out of the finished package, so what you upload is what gets reported here.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::OpenRead($msix)
try {
    # The .msix itself must contain the C++ headers/libs (a package file named just "string" is easy to lose).
    foreach ($must in 'sysroot/crt/include/string', 'sysroot/crt/include/vector', 'sysroot/crt/lib/x86_64/libcmt.lib', 'sysroot/sdk/include/um/windows.h') {
        if (-not ($zip.Entries | Where-Object { [uri]::UnescapeDataString($_.FullName) -like "*$must" })) { throw "MSIX is missing $must" }
    }
    Write-Host "MSIX contains the bundled sysroot ($($zip.Entries.Count) entries)." -ForegroundColor Green
    $entry = $zip.Entries | Where-Object { $_.FullName -eq 'AppxManifest.xml' } | Select-Object -First 1
    $rd = New-Object System.IO.StreamReader($entry.Open())
    $packed = [xml]$rd.ReadToEnd()
    $rd.Dispose()
} finally { $zip.Dispose() }
$ns = New-Object System.Xml.XmlNamespaceManager($packed.NameTable)
$ns.AddNamespace('f',   'http://schemas.microsoft.com/appx/manifest/foundation/windows10')
$ns.AddNamespace('uap', 'http://schemas.microsoft.com/appx/manifest/uap/windows10')
$id = $packed.SelectSingleNode('//f:Identity', $ns)
$ve = $packed.SelectSingleNode('//uap:VisualElements', $ns)
$packedEntry = $ve.GetAttribute('AppListEntry')
Write-Host "`nInside $(Split-Path $msix -Leaf)  (built $((Get-Item $msix).LastWriteTime)):" -ForegroundColor Cyan
Write-Host "  Identity Name : $($id.GetAttribute('Name'))"
Write-Host "  Publisher     : $($id.GetAttribute('Publisher'))"
Write-Host "  Version       : $($id.GetAttribute('Version'))"
Write-Host "  AppListEntry  : $packedEntry"
if ($Store -and $packedEntry -eq 'none' -and -not ($cfg.ContainsKey('HeadlessAppBypass') -and $cfg.HeadlessAppBypass)) {
    throw "Store package would be headless (AppListEntry=none) without the HeadlessAppBypass waiver."
}

if ($Store) {
    Write-Host "`nDone (Store, UNSIGNED on purpose): $msix" -ForegroundColor Green
    Write-Host "Upload it in Partner Center > your app > Submission > Packages. Microsoft signs it after certification."
    Write-Host "It cannot be installed locally - use the default Dev build for testing."
} else {
    & $signtool sign /fd SHA256 /f $PfxPath /p $PfxPassword $msix
    if ($LASTEXITCODE) { throw "signtool failed" }
    Write-Host "`nDone (Dev, self-signed): $msix" -ForegroundColor Green
    if (Test-Path "$out\Bytevite-dev.cer") {
        Write-Host "On each test machine, once (admin PowerShell):" -ForegroundColor Yellow
        Write-Host "  Import-Certificate -FilePath '$out\Bytevite-dev.cer' -CertStoreLocation Cert:\LocalMachine\TrustedPeople"
    }
    Write-Host "Install:  Add-AppxPackage '$msix'"
}