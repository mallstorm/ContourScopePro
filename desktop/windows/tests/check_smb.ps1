param([Parameter(Mandatory=$true)][string]$TestExe)
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
    throw 'SMB fixture must run only on a disposable GitHub-hosted CI runner'
}
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'SMB fixture runner not elevated'
}
$token = [Guid]::NewGuid().ToString('N').Substring(0,10)
$user = "csmb_$token"
$share = "ContourFixture_$token"
$account = "$env:COMPUTERNAME\$user"
$password = "Aa1!$([Guid]::NewGuid().ToString('N'))"
$parent = Join-Path $env:RUNNER_TEMP $share
$folder = Join-Path $parent 'share'
$other = Join-Path $parent 'not-shared'
$createdUser = $false
$createdShare = $false
try {
    $service = Get-Service LanmanServer
    if ($service.Status -ne 'Running') { throw 'Independent native SMB server service not running on CI host' }
    New-Item -ItemType Directory -Path $folder,$other,(Join-Path $folder 'folder'),(Join-Path $other 'child') | Out-Null
    [IO.File]::WriteAllBytes((Join-Path $folder 'hello.txt'),[Text.Encoding]::ASCII.GetBytes('Contour SMB fixture'))
    [IO.File]::WriteAllText((Join-Path $folder 'folder\inside.txt'),'nested')
    [IO.File]::WriteAllText((Join-Path $other 'not-in-share.txt'),'never traverse')
    New-Item -ItemType Junction -Path (Join-Path $folder 'junction') -Target $other | Out-Null
    New-LocalUser -Name $user -Password (ConvertTo-SecureString $password -AsPlainText -Force) -AccountNeverExpires -PasswordNeverExpires -UserMayNotChangePassword | Out-Null
    $createdUser = $true
    & icacls.exe $folder /grant "${account}:(OI)(CI)M" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'Fixture share ACL creation failed' }
    New-SmbShare -Name $share -Path $folder -ChangeAccess $account -EncryptData $true -CachingMode None | Out-Null
    $createdShare = $true
    $state = Get-SmbShare -Name $share
    if (-not $state.EncryptData -or $state.Path -ne $folder) { throw 'SMB fixture encryption/path not confirmed' }
    $env:CONTOUR_SMB_FIXTURE_PASSWORD = $password
    $env:CONTOUR_SMB_FIXTURE_TARGET = Join-Path $parent 'result.txt'
    & $TestExe $share $env:COMPUTERNAME $user
    if ($LASTEXITCODE -ne 0) { throw "Native SMB test failed (exit $LASTEXITCODE)" }
    if ([IO.File]::ReadAllText($env:CONTOUR_SMB_FIXTURE_TARGET) -ne 'Contour SMB fixture') { throw 'Independent fixture output mismatch' }
    $expected = Join-Path $parent 'result.txt.input'
    $expectedHash=(Get-FileHash -LiteralPath $expected -Algorithm SHA256).Hash
    foreach($remote in @('uploaded.bin','folder\inside-upload.bin')) {
        $path=Join-Path $folder $remote
        if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expectedHash) { throw 'Independent uploaded bytes mismatch' }
    }
    if ([IO.File]::ReadAllText((Join-Path $folder 'hello.txt')) -ne 'Contour SMB fixture') { throw 'Original remote file changed' }
    if (Test-Path (Join-Path $folder 'new-folder')) { throw 'Native delete not confirmed by server' }
    if (Test-Path (Join-Path $other 'escape.bin')) { throw 'Unexpected write through reparse path' }
    if (Test-Path (Join-Path $other 'escape-folder')) { throw 'Unexpected directory through reparse path' }
    if ((Get-ChildItem -LiteralPath $folder -Filter 'Contour-part-*').Count -ne 0) { throw 'Temporary upload not cleaned' }
} finally {
    Remove-Item Env:CONTOUR_SMB_FIXTURE_PASSWORD,Env:CONTOUR_SMB_FIXTURE_TARGET -ErrorAction SilentlyContinue
    try {
        if ($createdShare) { Remove-SmbShare -Name $share -Force -ErrorAction Stop }
    } finally {
        try {
            if ($createdUser) { Remove-LocalUser -Name $user -ErrorAction Stop }
        } finally {
            if (Test-Path $parent) {
                # Delete the reparse object separately; never recurse into its target.
                $link = Join-Path $folder 'junction'
                if (Test-Path $link) { [IO.Directory]::Delete($link) }
                Remove-Item $parent -Recurse -Force
            }
        }
    }
}
