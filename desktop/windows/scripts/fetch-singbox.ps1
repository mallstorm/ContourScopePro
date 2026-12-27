param([Parameter(Mandatory=$true)][string]$OutputDir)
$ErrorActionPreference = 'Stop'
$version = '1.14.11'
$work = Join-Path ([System.IO.Path]::GetTempPath()) ('contour-singbox-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $work -Force | Out-Null
function Fetch-Verified([string]$Url,[string]$Path,[string]$Expected) {
    Write-Host "Downloading pinned sing-box asset: $Url"
    $received=$false
    for($attempt=1;$attempt -le 3;$attempt++){
        try{
            Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing -TimeoutSec 60
            $received=$true;break
        }catch{
            Remove-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
            Write-Warning "Pinned download failed (attempt $attempt/3): $($_.Exception.Message)"
            if($attempt -lt 3){Start-Sleep -Seconds (2*$attempt)}
        }
    }
    if(!$received){
        # Same official URL and mandatory digest; independent Windows HTTP client.
        $curl=Get-Command curl.exe -ErrorAction SilentlyContinue
        if(!$curl){throw "Pinned download unavailable: $Url"}
        & $curl.Source --fail --location --retry 2 --retry-connrefused --connect-timeout 15 --max-time 90 --output $Path $Url
        if($LASTEXITCODE -ne 0){throw "Pinned download unavailable: $Url"}
    }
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
    # Exact FSF GPL text is carried in-tree, avoiding an unnecessary live license-host dependency.
    $localLicense=Join-Path $PSScriptRoot '..\licenses\GPL-3.0.txt'
    $licensePath=Join-Path $work 'GPL-3.0.txt'
    $licenseBytes=[Text.UTF8Encoding]::new($false).GetBytes([IO.File]::ReadAllText($localLicense).Replace("`r`n","`n"))
    [IO.File]::WriteAllBytes($licensePath,$licenseBytes)
    if((Get-FileHash -LiteralPath $licensePath -Algorithm SHA256).Hash.ToLowerInvariant() -ne '3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986'){throw 'Canonical GPL text SHA-256 mismatch'}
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
