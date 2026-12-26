param([Parameter(Mandatory=$true)][string]$OutputDir,[switch]$IncludeTor,[switch]$DpiOnly)
$ErrorActionPreference="Stop"
$tmp=Join-Path ([IO.Path]::GetTempPath()) ("Contour-Modules-"+[Guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
function Get-Verified($url,$file,$sha) {
  Write-Host "Downloading pinned asset $([IO.Path]::GetFileName($file))"
  for($attempt=1;$attempt -le 3;$attempt++){
    try { Invoke-WebRequest -Uri $url -OutFile $file -TimeoutSec 90; break }
    catch {
      if($attempt -eq 3){throw}
      $status=$_.Exception.Response.StatusCode
      if($status -and ([int]$status -lt 500) -and ([int]$status -ne 429)){throw}
      Start-Sleep -Seconds (3*$attempt)
    }
  }
  if((Get-FileHash -Algorithm SHA256 -LiteralPath $file).Hash.ToLowerInvariant() -ne $sha){throw "Pinned file mismatch: $([IO.Path]::GetFileName($file))"}
}
try {
  $dpiZip=Join-Path $tmp "byedpi.zip"
  Get-Verified "https://github.com/hufrea/byedpi/releases/download/v0.17.3/byedpi-17.3-x86_64-w64.zip" $dpiZip "70d2c94147193cb915f9c6eb5144b8d404dacbcfa90bda2383b6b211afafa456"
  $dpi=Join-Path $tmp "dpi";Expand-Archive $dpiZip -DestinationPath $dpi
  if((Get-FileHash (Join-Path $dpi "ciadpi.exe") -Algorithm SHA256).Hash.ToLowerInvariant() -ne "eb53ceeeb981cc6735ac24bb1e51e725280b86630e80fdf19ddc4ee4a5b54ef4"){throw "ByeDPI executable hash mismatch"}
  Get-Verified "https://raw.githubusercontent.com/hufrea/byedpi/v0.17.3/LICENSE" (Join-Path $dpi "LICENSE") "18c854c6c25dffefe4b522cf1bdf5d15278a25ca785948258bddb94393f575eb"
  $dpiOut=New-Item -ItemType Directory -Force (Join-Path $OutputDir "dpi")
  Copy-Item (Join-Path $dpi "ciadpi.exe"),(Join-Path $dpi "LICENSE") $dpiOut.FullName -Force
  if($DpiOnly){return}
  $i2pZip=Join-Path $tmp "i2pd.zip"
  Get-Verified "https://github.com/PurpleI2P/i2pd/releases/download/3.0.0/i2pd_3.0.0_win64_mingw.zip" $i2pZip "973abdd5793e05cd21171ee701f3e2603d756543872dfb81d0a5c2d1a3ff3fb3"
  $i2p=Join-Path $tmp "i2p";Expand-Archive $i2pZip -DestinationPath $i2p
  if((Get-FileHash (Join-Path $i2p "i2pd.exe") -Algorithm SHA256).Hash.ToLowerInvariant() -ne "6f501e1f4625ad5f3f1075e2fd4f4096aaf664386b04c526cee9b05a7301c2a2"){throw "i2pd executable hash mismatch"}
  Get-Verified "https://raw.githubusercontent.com/PurpleI2P/i2pd/3.0.0/LICENSE" (Join-Path $i2p "LICENSE") "eb5ac2a5ede8cd6bed9e6d93ad943119a73bfaba378f21bafa307f9b026b2034"
  $i2pOut=New-Item -ItemType Directory -Force (Join-Path $OutputDir "i2p")
  Copy-Item (Join-Path $i2p "i2pd.exe"),(Join-Path $i2p "LICENSE"),(Join-Path $i2p "contrib/certificates") $i2pOut.FullName -Recurse -Force
  # Do not distribute vendor service scripts, sample public consoles or tunnels.
  Write-Host "Verified native ByeDPI 0.17.3 and i2pd 3.0.0; no service registered"
  if($IncludeTor) {
    $torArchive=Join-Path $tmp "tor.tar.gz";$sig=Join-Path $tmp "tor.tar.gz.asc"
    $url="https://dist.torproject.org/torbrowser/16.0.4/tor-expert-bundle-windows-x86_64-16.0.4.tar.gz"
    Get-Verified $url $torArchive "a604c095282582fb7a466a47c945715f0ea148cbe8bbfe71a070970c702dbbd9"
    Invoke-WebRequest -Uri "$url.asc" -OutFile $sig -TimeoutSec 60
    $key=Join-Path $tmp "tor.key"
    $finger="EF6E286DDA85EA2A4BA7DE684E2C6E8793298290"
    Invoke-WebRequest -Uri "https://keys.openpgp.org/vks/v1/by-fingerprint/$finger" -OutFile $key -TimeoutSec 60
    $gpg=Get-Command gpg.exe -ErrorAction SilentlyContinue
    if($gpg){$gpg=$gpg.Source}else{$gpg=Join-Path $env:ProgramFiles "Git/usr/bin/gpg.exe"}
    if(-not(Test-Path -LiteralPath $gpg)){throw "GnuPG is required to verify Tor upstream signature"}
    $gpgHome=New-Item -ItemType Directory (Join-Path $tmp "gnupg")
    # Git-for-Windows gpg uses MSYS paths. Relative paths in a controlled
    # working directory work with both MSYS and native GnuPG.
    Push-Location $tmp
    try {
      & $gpg --homedir ./gnupg --batch --import ./tor.key
      if($LASTEXITCODE){throw "Tor key import failed"}
      $fingerprints=& $gpg --homedir ./gnupg --batch --with-colons --fingerprint
      if($LASTEXITCODE -or -not (($fingerprints -join "`n") -match "fpr:::::::::${finger}:")){throw "Tor key fingerprint mismatch"}
      $result=& $gpg --homedir ./gnupg --batch --status-fd 1 --verify ./tor.tar.gz.asc ./tor.tar.gz 2>&1
      if($LASTEXITCODE -or -not (($result -join "`n") -match "(?m)^\[GNUPG:\] VALIDSIG .* $finger\s*$")){throw "Tor signature validation failed"}
    } finally {Pop-Location}
    $torDir=New-Item -ItemType Directory (Join-Path $tmp "tor")
    tar.exe -xzf $torArchive -C $torDir.FullName
    if($LASTEXITCODE){throw "Tor archive extraction failed"}
    $bin=@(Get-ChildItem $torDir.FullName -Recurse -File -Filter "tor.exe")
    if($bin.Count -ne 1){throw "Expected one Tor binary"}
    $torOut=New-Item -ItemType Directory -Force (Join-Path $OutputDir "tor")
    Copy-Item (Join-Path $torDir.FullName "*") $torOut.FullName -Recurse -Force
    Write-Host "Tor verified 16.0.4: $((Get-FileHash $bin[0].FullName -Algorithm SHA256).Hash.ToLowerInvariant())"
    Write-Host "Tor binary path: $($bin[0].FullName.Substring($torDir.FullName.Length+1))"
  }
} finally {Remove-Item -LiteralPath $tmp -Recurse -Force}
