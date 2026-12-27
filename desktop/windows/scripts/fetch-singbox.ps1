param([Parameter(Mandatory=$true)][string]$OutputDir)
$ErrorActionPreference = 'Stop'
$version = '1.14.11'
$work = Join-Path ([System.IO.Path]::GetTempPath()) ('contour-singbox-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $work -Force | Out-Null
function Fetch-Verified([string]$Url,[string]$Path,[string]$Expected) {
    Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing
    if ((Get-FileHash -Path $Path -Algorithm SHA256).Hash.ToLowerInvariant() -ne $Expected) { throw "SHA-256 mismatch: $Url" }
}
try {
    $zip = Join-Path $work 'windows.zip'
    Fetch-Verified 'https://github.com/SagerNet/sing-box/releases/download/v1.14.11/sing-box-1.14.11-windows-amd64.zip' $zip '8cccfc8e6c8f1fe5c52095f62140b86c0b507a94b94010db4281b7dec7c27405'
    Expand-Archive -LiteralPath $zip -DestinationPath $work
    $extract = Join-Path $work "sing-box-$version-windows-amd64"
    $exe = Join-Path $extract 'sing-box.exe'
    if ((Get-FileHash $exe -Algorithm SHA256).Hash.ToLowerInvariant() -ne '221a7ecb4e3caa723f77976ed4e085d625f54d776d1425492aeef4a90cb814d6') { throw 'Executable SHA-256 mismatch' }
    Fetch-Verified 'https://codeload.github.com/SagerNet/sing-box/tar.gz/refs/tags/v1.14.11' (Join-Path $work 'source.tar.gz') '908c737fe93e1c30c68ab3603cb0967db2b29f87027c072ca5fc26ca607336be'
    Fetch-Verified 'https://www.gnu.org/licenses/gpl-3.0.txt' (Join-Path $work 'GPL-3.0.txt') '3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986'
    New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
    Copy-Item -LiteralPath $exe,(Join-Path $extract 'LICENSE'),(Join-Path $work 'source.tar.gz'),(Join-Path $work 'GPL-3.0.txt') -Destination $OutputDir -Force
    @'
Unmodified separately executed upstream sing-box 1.14.11, GPL-3.0-or-later.
Release: https://github.com/SagerNet/sing-box/releases/tag/v1.14.11
Source: https://github.com/SagerNet/sing-box/tree/v1.14.11
Revision: dd41fd809165ededc39f55d8017713cc7a223b30
The exact upstream source archive and GPL text accompany this development module.
Dependency and build information: go.mod, go.sum, Makefile and upstream release workflows in source.tar.gz.
Contour is a separate program communicating over authenticated loopback sockets and stdin.
No endorsement or affiliation implied. Naive/libcronet is not bundled or enabled.
'@ | Set-Content -LiteralPath (Join-Path $OutputDir 'SOURCE.md') -Encoding UTF8
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
