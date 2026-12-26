param([Parameter(Mandatory=$true)][string]$OutputDir)
$ErrorActionPreference = "Stop"
$sha = "c7172078fca4711bcd92a4774dcd1822544579c58816197575c47533317fd8d1"
$binary = "1d9674327972a21afd4c906a7a72bb0856935aa9e0227c87f34f03d11a88bddf"
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("Contour-Xray-" + [Guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
try {
  $zip = Join-Path $tmp "Xray-windows-64.zip"
  Invoke-WebRequest -Uri "https://github.com/XTLS/Xray-core/releases/download/v26.7.28/Xray-windows-64.zip" -OutFile $zip
  if ((Get-FileHash $zip -Algorithm SHA256).Hash.ToLowerInvariant() -ne $sha) { throw "Xray archive SHA-256 mismatch" }
  $folder = Join-Path $tmp "unpacked"
  Expand-Archive $zip -DestinationPath $folder
  if ((Get-FileHash (Join-Path $folder "xray.exe") -Algorithm SHA256).Hash.ToLowerInvariant() -ne $binary) { throw "Xray.exe SHA-256 mismatch" }
  New-Item -ItemType Directory -Force $OutputDir | Out-Null
  foreach ($file in @("xray.exe","geoip.dat","geosite.dat","LICENSE","README.md")) {
    Copy-Item (Join-Path $folder $file) (Join-Path $OutputDir $file) -Force
  }
  Write-Host "Verified pinned Xray 26.7.28 archive and binary"
} finally { Remove-Item $tmp -Recurse -Force }
