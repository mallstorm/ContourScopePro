param([Parameter(Mandatory=$true)][string]$OutputDir)
$ErrorActionPreference="Stop"
$tmp=Join-Path ([IO.Path]::GetTempPath()) ("Contour-WebView2-"+[Guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
try {
  $zip=Join-Path $tmp "sdk.zip"
  $url="https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.3856.49/microsoft.web.webview2.1.0.3856.49.nupkg"
  Invoke-WebRequest -Uri $url -OutFile $zip -TimeoutSec 120
  if((Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLowerInvariant() -ne "bc0f76eb911b569838dc4aa8f8d325269b966bedb592863d26211aef3a099f1a"){throw "WebView2 SDK archive SHA mismatch"}
  $sdk=Join-Path $tmp "sdk";Expand-Archive $zip -DestinationPath $sdk
  $out=New-Item -ItemType Directory -Force $OutputDir
  $inc=New-Item -ItemType Directory -Force (Join-Path $out "include")
  Copy-Item (Join-Path $sdk "build/native/include/WebView2.h"),(Join-Path $sdk "build/native/include/WebView2EnvironmentOptions.h") $inc.FullName -Force
  Copy-Item (Join-Path $sdk "build/native/x64/WebView2LoaderStatic.lib"),(Join-Path $sdk "LICENSE.txt"),(Join-Path $sdk "NOTICE.txt") $out.FullName -Force
  Write-Host "Verified SDK and static x64 loader only; no browser runtime installed"
} finally { Remove-Item -LiteralPath $tmp -Recurse -Force }
