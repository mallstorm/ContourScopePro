param([Parameter(Mandatory=$true)][string]$OutputDir)
$ErrorActionPreference = "Stop"
$sha = "911102b2e68f91e38c44a54081657c25c586a1f4119a809b68e24c2e382a369d"
$binary = "ae822a90c80378365c4656b6606b3f226d36aa7cd4c1255c37fb8f031fcab3eb"
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("Contour-Xray-" + [Guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
try {
  $zip = Join-Path $tmp "Xray-windows-64.zip"
  Invoke-WebRequest -Uri "https://github.com/XTLS/Xray-core/releases/download/v26.12.22/Xray-windows-64.zip" -OutFile $zip
  if ((Get-FileHash $zip -Algorithm SHA256).Hash.ToLowerInvariant() -ne $sha) { throw "Xray archive SHA-256 mismatch" }
  $folder = Join-Path $tmp "unpacked"
  Expand-Archive $zip -DestinationPath $folder
  if ((Get-FileHash (Join-Path $folder "xray.exe") -Algorithm SHA256).Hash.ToLowerInvariant() -ne $binary) { throw "Xray.exe SHA-256 mismatch" }
  # Use the exact redistributable vendor archive, with its own license, not an unsigned driver build.
  $driverZip = Join-Path $tmp "wintun-0.14.1.zip"
  Invoke-WebRequest -Uri "https://www.wintun.net/builds/wintun-0.14.1.zip" -OutFile $driverZip
  if ((Get-FileHash $driverZip -Algorithm SHA256).Hash.ToLowerInvariant() -ne "07c256185d6ee3652e09fa55c0b673e2624b565e02c4b9091c79ca7d2f24ef51") { throw "Vendor Wintun archive hash mismatch" }
  $driverFolder = Join-Path $tmp "driver-vendor"
  Expand-Archive $driverZip -DestinationPath $driverFolder
  $dll = Join-Path $driverFolder "wintun/bin/amd64/wintun.dll"
  $expectedDriver = "e5da8447dc2c320edc0fc52fa01885c103de8c118481f683643cacc3220dafce"
  if ((Get-FileHash $dll -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expectedDriver) { throw "Vendor Wintun DLL hash mismatch" }
  if ((Get-FileHash (Join-Path $folder "wintun.dll") -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expectedDriver) { throw "Xray Wintun does not match official vendor binary" }
  $sig = Get-AuthenticodeSignature -FilePath $dll
  if ($sig.Status -ne "Valid" -or $sig.SignerCertificate.Subject -notmatch "CN=WireGuard LLC") { throw "Wintun vendor Authenticode verification failed: $($sig.Status)" }
  New-Item -ItemType Directory -Force $OutputDir | Out-Null
  Copy-Item $dll (Join-Path $OutputDir "wintun.dll") -Force
  Copy-Item (Join-Path $driverFolder "wintun/LICENSE.txt") (Join-Path $OutputDir "Wintun-LICENSE.txt") -Force
  foreach ($file in @("xray.exe","geoip.dat","geosite.dat","LICENSE","README.md")) {
    Copy-Item (Join-Path $folder $file) (Join-Path $OutputDir $file) -Force
  }
  Write-Host "Verified pinned Xray 26.12.22 and signed official Wintun 0.14.1"
} finally { Remove-Item $tmp -Recurse -Force }
