param(
  [string]$BuildDir = "windows-build",
  [string]$Configuration = "Release",
  [string]$OutputDir = "windows-artifacts"
)
$ErrorActionPreference = "Stop"
$build = (Resolve-Path $BuildDir).Path
$out = New-Item -ItemType Directory -Force $OutputDir
$stage = Join-Path $build "portable-stage"
cmake --install $build --config $Configuration --prefix $stage
if ($LASTEXITCODE) { throw "Install failed" }
$exe = Join-Path $stage "Contour.exe"
$signature = Get-AuthenticodeSignature $exe
$signature | Select-Object Status,StatusMessage | ConvertTo-Json | Set-Content (Join-Path $out "authenticode.json")
$driver = Join-Path $stage "Modules/xray/wintun.dll"
if (Test-Path -LiteralPath $driver) {
  $ds = Get-AuthenticodeSignature -FilePath $driver
  if ($ds.Status -ne "Valid" -or $ds.SignerCertificate.Subject -notmatch "CN=WireGuard LLC") { throw "Wintun package signature invalid" }
  $ds | Select-Object Status,StatusMessage,@{Name="Signer";Expression={$_.SignerCertificate.Subject}} | ConvertTo-Json | Set-Content (Join-Path $out "wintun-authenticode.json")
}
$dpi = Join-Path $stage "Modules/dpi/ciadpi.exe"
if (Test-Path -LiteralPath $dpi) {
  $dpiHash=(Get-FileHash -Algorithm SHA256 -LiteralPath $dpi).Hash.ToLowerInvariant()
  if($dpiHash -ne "eb53ceeeb981cc6735ac24bb1e51e725280b86630e80fdf19ddc4ee4a5b54ef4"){throw "Packaged ByeDPI SHA mismatch"}
  "$dpiHash  Modules/dpi/ciadpi.exe" | Set-Content (Join-Path $out "byedpi-sha256.txt")
}
$tor=Join-Path $stage "Modules/tor/tor/tor.exe"
if (Test-Path -LiteralPath $tor) {
  $torHash=(Get-FileHash -Algorithm SHA256 -LiteralPath $tor).Hash.ToLowerInvariant()
  if($torHash -ne "67a4e82af0ff88e04d0cda06d185ce9f140001f182d485295f6e0442925abf43"){throw "Packaged Tor SHA mismatch"}
  "$torHash  Modules/tor/tor/tor.exe" | Set-Content (Join-Path $out "tor-sha256.txt")
}
$i2p=Join-Path $stage "Modules/i2p/i2pd.exe"
if(Test-Path -LiteralPath $i2p) {
  $i2pHash=(Get-FileHash -Algorithm SHA256 -LiteralPath $i2p).Hash.ToLowerInvariant()
  if($env:CONTOUR_I2P_EXPECTED_SHA -and $i2pHash -ne $env:CONTOUR_I2P_EXPECTED_SHA){throw "Packaged I2P SHA mismatch"}
  "$i2pHash  Modules/i2p/i2pd.exe" | Set-Content (Join-Path $out "i2p-sha256.txt")
}
# This pipeline never reads Android signing secrets and never publishes a release.
if ($signature.Status -ne "NotSigned") { throw "Unexpected signed main EXE in explicitly unsigned development packaging" }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -property installationPath
$dumpbin = Get-ChildItem (Join-Path $vs "VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe") | Sort-Object FullName -Descending | Select-Object -First 1
$imports = & $dumpbin.FullName /dependents $exe
if ($LASTEXITCODE) { throw "dumpbin failed" }
$imports | Set-Content (Join-Path $out "pe-imports.txt")
if (($imports -join "`n") -match "(?i)\bwlanapi\.dll\b") { throw "Optional WLAN DLL became a mandatory import" }
if (($imports -join "`n") -match "(?i)\b(?:mf|mfplat|mfreadwrite)\.dll\b") { throw "Optional Media Foundation DLL became a mandatory main import" }
$importSymbols = & $dumpbin.FullName /imports $exe
if ($LASTEXITCODE -or (($importSymbols -join "`n") -match "\b(?:GetDpiForWindow|SetProcessDpiAwarenessContext|BCryptHash)\b")) { throw "Unexpected mandatory post-Server-2012 symbol" }
if (($imports -join "`n") -match "(?i)(msvcp|vcruntime|libc\+\+|libgcc|libwinpthread|libcurl|libssl|libcrypto|WebView2Loader|Qt[56]|node)\S*\.dll") {
  throw "Unexpected non-system runtime dependency"
}
$hostExe=Join-Path $stage "ContourRouteHost.exe"
$hostSignature=Get-AuthenticodeSignature -LiteralPath $hostExe
$hostSignature | Select-Object Status,StatusMessage | ConvertTo-Json | Set-Content (Join-Path $out "route-host-authenticode.json")
if($hostSignature.Status -ne "NotSigned"){throw "Unexpected signed route host in unsigned development packaging"}
$hostImports=& $dumpbin.FullName /dependents $hostExe
if($LASTEXITCODE){throw "Route host PE inspection failed"}
$hostImports | Set-Content (Join-Path $out "route-host-pe-imports.txt")
if(($hostImports -join "`n") -match "(?i)\bwlanapi\.dll\b"){throw "Route host has mandatory WLAN dependency"}
if(($hostImports -join "`n") -match "(?i)(msvcp|vcruntime|libc\+\+|libgcc|libwinpthread|libcurl|libssl|libcrypto|WebView2Loader|Qt[56]|node)\S*\.dll"){throw "Unexpected route host dependency"}
$qrHost=Join-Path $stage "ContourQrCameraHost.exe"
$qrSignature=Get-AuthenticodeSignature -LiteralPath $qrHost
if($qrSignature.Status -ne "NotSigned"){throw "Unexpected signed QR host in unsigned development packaging"}
$qrPin=Get-Content -LiteralPath (Join-Path $build "generated/$Configuration/contour_qr_camera_host_pin.hpp") -Raw
if($qrPin -notmatch '#define CONTOUR_QR_CAMERA_HOST_SHA "([0-9a-f]{64})"'){throw "Missing same-build QR host pin"}
$qrExpected=$Matches[1]
$qrHash=(Get-FileHash -Algorithm SHA256 -LiteralPath $qrHost).Hash.ToLowerInvariant()
if($qrHash -ne $qrExpected){throw "Packaged QR host SHA mismatch"}
$qrImports=& $dumpbin.FullName /dependents $qrHost
if($LASTEXITCODE -or (($qrImports -join "`n") -match "(?i)\b(?:mf|mfplat|mfreadwrite)\.dll\b|(?:msvcp|vcruntime|libc\+\+|libgcc|libwinpthread|libcurl|libssl|libcrypto|WebView2Loader|Qt[56]|node)\S*\.dll")){throw "Unexpected mandatory QR host dependency"}
$qrImports | Set-Content (Join-Path $out "qr-host-pe-imports.txt")
"$qrHash  ContourQrCameraHost.exe" | Set-Content (Join-Path $out "qr-host-sha256.txt")

# Freeze exact ordinary imports for all packaged binaries. The user check needs
# only the in-box x64 Windows PowerShell, never Python, SDK or an installer.
$inventory = Join-Path $stage "Docs/PE-import-inventory.json"
python (Join-Path $PSScriptRoot "pe-import-inventory.py") --self-test
if($LASTEXITCODE){throw "PE inventory fixture failed"}
python (Join-Path $PSScriptRoot "pe-import-inventory.py") $stage $inventory
if($LASTEXITCODE){throw "PE inventory failed"}
$preflight=Join-Path $stage "Check-Compatibility.ps1"
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "Check-Compatibility.ps1") -Destination $preflight -Force
$windowsPowerShell=Join-Path $env:SystemRoot "System32/WindowsPowerShell/v1.0/powershell.exe"
$preflightOutput=& $windowsPowerShell -NoProfile -NonInteractive -File $preflight -RequireCore -SelfTest
$preflightExit=$LASTEXITCODE
$preflightJson=$preflightOutput -join "`n"
$preflightResult=$preflightJson | ConvertFrom-Json
if($preflightResult.schema -ne 1 -or !$preflightResult.binaries){throw "Invalid preflight report"}
$preflightJson | Set-Content (Join-Path $out "compatibility-preflight.json")
Copy-Item -LiteralPath $inventory -Destination $out
Write-Host ("PE_COMPATIBILITY "+($preflightResult.binaries | Select-Object binary,issues,adjacent_not_loaded | ConvertTo-Json -Depth 6 -Compress))
if($preflightExit){throw "Core static compatibility preflight failed"}
# Only hosted CI runs the disposable signature proof. The real stage and
# development archive intentionally remain unsigned.
if($env:GITHUB_ACTIONS -eq 'true' -and $env:RUNNER_ENVIRONMENT -eq 'github-hosted'){
  $sdkBins=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits/10/bin'
  $versions=Get-ChildItem -LiteralPath $sdkBins -Directory | Where-Object {$_.Name -match '^\d+\.\d+\.\d+\.\d+$'} | Sort-Object {[version]$_.Name} -Descending
  $signTool=$versions | ForEach-Object {Join-Path $_.FullName 'x64/signtool.exe'} | Where-Object {Test-Path -LiteralPath $_ -PathType Leaf} | Select-Object -First 1
  if(!$signTool){throw 'Windows SDK SignTool not found'}
  & $windowsPowerShell -NoProfile -NonInteractive -File (Join-Path $PSScriptRoot 'test-authenticode.ps1') -Stage $stage -SignTool $signTool -OutputReceipt (Join-Path $out 'authenticode-test.json')
  if($LASTEXITCODE){throw 'Disposable Authenticode proof failed'}
} else {Write-Host 'Disposable Authenticode proof not run outside GitHub-hosted CI.'}
$zip = Join-Path $out "ContourScopePro-Windows-x64-Development-Unsigned.zip"
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -Force
$hashes = @($exe,$hostExe,$qrHost,$zip) | ForEach-Object {
  $hash = Get-FileHash -Algorithm SHA256 $_
  "$($hash.Hash.ToLowerInvariant())  $([IO.Path]::GetFileName($_))"
}
$hashes | Set-Content (Join-Path $out "SHA256SUMS.txt")
@{
  schema=1
  classification="development-unsigned"
  full_ready=$false
  revision=$env:GITHUB_SHA
  os=(Get-CimInstance Win32_OperatingSystem | Select-Object Caption,Version,BuildNumber)
  architecture=$env:PROCESSOR_ARCHITECTURE
  compiler=(& $dumpbin.FullName /headers $exe | Select-String "machine")
  target_os_acceptance="Windows 10 22H2 and Windows 11 remain pending; hosted Windows Server is not equivalent"
} | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $out "build-environment.json")
Copy-Item (Join-Path $build "ctest-results.xml") $out -ErrorAction SilentlyContinue

# Local owned memory observations from actual normal-entry UI and supervised DPI chain.
foreach($measurement in @((Join-Path $build "ui-evidence/resource-memory-ui.json"),(Join-Path $build "resource-memory-gateway.json"))){
  if(Test-Path -LiteralPath $measurement){
    $raw=Get-Content -LiteralPath $measurement -Raw
    $parsed=$raw | ConvertFrom-Json
    if(!$parsed.samples -or $parsed.samples.Count -lt 5){throw "Incomplete resource memory observation"}
    Copy-Item -LiteralPath $measurement -Destination $out
    Write-Host ("RESOURCE_MEMORY "+($parsed | ConvertTo-Json -Depth 8 -Compress))
  }
}
