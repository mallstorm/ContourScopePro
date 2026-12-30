# Disposable workflow-only Authenticode proof. Never signs the actual package,
# exports a private key, uses Android secrets, or publishes a signed artifact.
param(
 [Parameter(Mandatory=$true)][string]$Stage,
 [Parameter(Mandatory=$true)][string]$SignTool,
 [Parameter(Mandatory=$true)][string]$OutputReceipt
)
$ErrorActionPreference='Stop'
if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){throw 'Signing proof requires a disposable GitHub-hosted runner.'}
$root=Join-Path $env:RUNNER_TEMP ('contour-sign-test-'+[Guid]::NewGuid().ToString('N'))
$names=@('Contour.exe','ContourRouteHost.exe')
$qrHostName='ContourQrCameraHost.exe' # included unchanged in compatibility inventory; its pin is embedded before main link
$before=@{}
$cert=$null
try{
    New-Item -ItemType Directory -Path (Join-Path $root 'Docs') -Force | Out-Null
    foreach($name in $names){
        $original=Join-Path $Stage $name
        $before[$name]=(Get-FileHash -LiteralPath $original -Algorithm SHA256).Hash
        Copy-Item -LiteralPath $original -Destination (Join-Path $root $name)
    }
    $qrOriginal=Join-Path $Stage $qrHostName
    $qrBefore=(Get-FileHash -LiteralPath $qrOriginal -Algorithm SHA256).Hash
    Copy-Item -LiteralPath $qrOriginal -Destination (Join-Path $root $qrHostName)
    # First inventory is intentionally unsigned; signing must invalidate it.
    $inventory=Join-Path $root 'Docs/PE-import-inventory.json'
    python (Join-Path $PSScriptRoot 'pe-import-inventory.py') $root $inventory
    if($LASTEXITCODE){throw 'Unsigned fixture inventory failed'}
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Check-Compatibility.ps1') -Destination $root
    $cert=New-SelfSignedCertificate -Type CodeSigningCert -Subject ('CN=Contour CI TEST ONLY '+[Guid]::NewGuid()) -CertStoreLocation 'Cert:\CurrentUser\My' -KeyExportPolicy NonExportable -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddHours(4)
    if(!$cert -or !$cert.HasPrivateKey -or !$cert.Thumbprint){throw 'Test certificate not created'}
    # Keep the test certificate deliberately untrusted. Native verification
    # must distinguish an intact untrusted signature from a corrupted digest.
    # No trusted-root or TrustedPublisher store is modified.
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace ContourSigningProof {
    public static class Trust {
        [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
        struct FILE_INFO {
            public UInt32 cbStruct;
            [MarshalAs(UnmanagedType.LPWStr)] public string path;
            public IntPtr file, subject;
        }
        [StructLayout(LayoutKind.Sequential)]
        struct TRUST_DATA {
            public UInt32 cbStruct;
            public IntPtr policy, sip;
            public UInt32 ui, revocation, unionChoice;
            public IntPtr fileInfo;
            public UInt32 stateAction;
            public IntPtr stateData, url;
            public UInt32 flags, uiContext;
            public IntPtr signatureSettings;
        }
        [DllImport("wintrust.dll", ExactSpelling=true)]
        [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
        static extern int WinVerifyTrust(IntPtr hwnd, ref Guid action, ref TRUST_DATA data);
        public static string Result(string path) {
            FILE_INFO file=new FILE_INFO();
            file.cbStruct=(UInt32)Marshal.SizeOf(typeof(FILE_INFO)); file.path=path;
            IntPtr ptr=Marshal.AllocHGlobal(Marshal.SizeOf(typeof(FILE_INFO)));
            try {
                Marshal.StructureToPtr(file,ptr,false);
                TRUST_DATA data=new TRUST_DATA();
                data.cbStruct=(UInt32)Marshal.SizeOf(typeof(TRUST_DATA));
                data.ui=2; data.revocation=0; data.unionChoice=1; data.fileInfo=ptr;
                data.flags=0x1000; // cache-only URL retrieval, no timestamp service
                Guid action=new Guid("00AAC56B-CD44-11d0-8CC2-00C04FC295EE");
                return WinVerifyTrust(new IntPtr(-1),ref action,ref data).ToString("X8");
            } finally {Marshal.DestroyStructure(ptr,typeof(FILE_INFO));Marshal.FreeHGlobal(ptr);}
        }
    }
}
'@
    foreach($name in $names){
        $file=Join-Path $root $name
        & $SignTool sign /fd SHA256 /sha1 $cert.Thumbprint /s My $file
        if($LASTEXITCODE){throw "Test signing failed: $name"}
        $sig=Get-AuthenticodeSignature -LiteralPath $file
        if(!$sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint -or $sig.TimeStamperCertificate){throw "Unexpected test signature identity: $name"}
        $intact=[ContourSigningProof.Trust]::Result($file)
        if($intact -ne '800B0109'){throw "Expected deliberately untrusted but intact signature: $name ($intact)"}
        if((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -eq $before[$name]){throw 'Signing did not change file digest'}
        # Corrupt one byte in the first nonempty raw PE section, not the
        # checksum/security directory excluded from Authenticode hashing.
        $bytes=[IO.File]::ReadAllBytes($file)
        $pe=[BitConverter]::ToInt32($bytes,60)
        $sections=[BitConverter]::ToUInt16($bytes,$pe+6)
        $opt=[BitConverter]::ToUInt16($bytes,$pe+20)
        $changed=$false
        for($i=0;$i -lt $sections;$i++){
            $entry=$pe+24+$opt+40*$i
            $size=[BitConverter]::ToUInt32($bytes,$entry+16)
            $offset=[BitConverter]::ToUInt32($bytes,$entry+20)
            if($size -gt 0 -and $offset -gt 0 -and $offset -lt $bytes.Length){
                $bytes[$offset]=$bytes[$offset] -bxor 1
                $changed=$true;break
            }
        }
        if(!$changed){throw 'No PE section for negative digest fixture'}
        # Preserve the EXE suffix for Windows SIP detection. The negative
        # fixture is removed before the next inventory and is never executed.
        $corruptDir=Join-Path $root 'negative'
        New-Item -ItemType Directory -Path $corruptDir -Force | Out-Null
        $corrupt=Join-Path $corruptDir $name
        [IO.File]::WriteAllBytes($corrupt,$bytes)
        try {
            $bad=[ContourSigningProof.Trust]::Result($corrupt)
            if($bad -ne '80096010'){throw "Expected corrupted Authenticode digest: $name ($bad)"}
        } finally {Remove-Item -LiteralPath $corrupt -Force}
    }
    $ps=Join-Path $env:SystemRoot 'System32/WindowsPowerShell/v1.0/powershell.exe'
    $check=Join-Path $root 'Check-Compatibility.ps1'
    $stale=& $ps -NoProfile -NonInteractive -File $check
    if($LASTEXITCODE){throw 'Stale inventory diagnostic did not run'}
    $staleResult=($stale -join "`n") | ConvertFrom-Json
    foreach($name in $names){
        $row=@($staleResult.binaries|Where-Object {$_.binary -eq $name})
        if($row.Count -ne 1 -or $row[0].issues -notcontains 'binary hash mismatch'){throw "Stale pre-sign hash not rejected: $name"}
    }
    # Same order required for a future real, separately approved release:
    # sign + verify both first-party EXEs, then inventory/preflight, ZIP and hashes.
    # For a real signed QR host, sign it before computing its embedded pin and linking/signing the main EXE.
    python (Join-Path $PSScriptRoot 'pe-import-inventory.py') $root $inventory
    if($LASTEXITCODE){throw 'Signed fixture inventory failed'}
    $fresh=& $ps -NoProfile -NonInteractive -File $check -RequireCore
    if($LASTEXITCODE){throw 'Signed fixture compatibility verification failed'}
    $freshResult=($fresh -join "`n") | ConvertFrom-Json
    if(@($freshResult.binaries|Where-Object {$_.issues.Count -gt 0}).Count -ne 0){throw 'Post-sign inventory validation failed'}
    foreach($name in $names){
        $actual=Get-AuthenticodeSignature -LiteralPath (Join-Path $Stage $name)
        if($actual.Status -ne 'NotSigned' -or (Get-FileHash -LiteralPath (Join-Path $Stage $name) -Algorithm SHA256).Hash -ne $before[$name]){throw "Unsigned stage modified: $name"}
    }
    if((Get-FileHash -LiteralPath $qrOriginal -Algorithm SHA256).Hash -ne $qrBefore -or (Get-FileHash -LiteralPath (Join-Path $root $qrHostName) -Algorithm SHA256).Hash -ne $qrBefore){throw 'Unsigned QR host modified'}
    @{scope='disposable CI test signing only';published=$false;public_trust=$false;timestamped=$false;both_signature_digests_verified=$true;deliberately_untrusted=$true;tampered_digests_rejected=$true;stale_inventory_rejected=$true;post_sign_inventory_verified=$true;original_stage_unchanged=$true} | ConvertTo-Json | Set-Content -LiteralPath $OutputReceipt
    Write-Host 'AUTHENTICODE_TEST two test-only untrusted signature digests verified; tampered files rejected; stale hashes rejected; new inventory passed; unsigned package unchanged'
} finally {
    try{if($cert){Remove-Item -LiteralPath ('Cert:\CurrentUser\My\'+$cert.Thumbprint) -DeleteKey -ErrorAction Stop}}
    finally{if(Test-Path -LiteralPath $root){Remove-Item -LiteralPath $root -Recurse -Force}}
}
