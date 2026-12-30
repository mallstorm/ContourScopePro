# Read-only package diagnostics. PowerShell 4+ x64; no admin, network or app startup.
param([switch]$RequireCore, [switch]$SelfTest)
$ErrorActionPreference = 'Stop'
if ([IntPtr]::Size -ne 8) { throw 'The x64 PowerShell host is required.' }
$root = $PSScriptRoot
$manifestPath = Join-Path $root 'Docs\PE-import-inventory.json'
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
if ($manifest.schema -ne 1 -or !$manifest.binaries -or $manifest.binaries.Count -gt 256) { throw 'Invalid PE inventory.' }
if (-not ('ContourCompatibility.Native' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace ContourCompatibility {
    public static class Native {
        [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true, ExactSpelling=true)]
        public static extern IntPtr LoadLibraryExW(string name, IntPtr file, UInt32 flags);
        [DllImport("kernel32.dll", CharSet=CharSet.Ansi, ExactSpelling=true, EntryPoint="GetProcAddress")]
        public static extern IntPtr GetName(IntPtr module, string name);
        [DllImport("kernel32.dll", ExactSpelling=true, EntryPoint="GetProcAddress")]
        public static extern IntPtr GetOrdinal(IntPtr module, IntPtr ordinal);
        [DllImport("kernel32.dll", ExactSpelling=true)]
        public static extern bool FreeLibrary(IntPtr module);
    }
}
'@
}
if ($SelfTest) {
    $kernel = [ContourCompatibility.Native]::LoadLibraryExW('kernel32.dll',[IntPtr]::Zero,0x800)
    if ($kernel -eq [IntPtr]::Zero) { throw 'System32 load fixture failed.' }
    try {
        if ([ContourCompatibility.Native]::GetName($kernel,'GetCurrentProcessId') -eq [IntPtr]::Zero -or [ContourCompatibility.Native]::GetName($kernel,'ContourMissingSymbol_6dd805da') -ne [IntPtr]::Zero) { throw 'Import lookup fixture failed.' }
        $missing = [ContourCompatibility.Native]::LoadLibraryExW('contour_missing_fixture_6dd805da.dll',[IntPtr]::Zero,0x800)
        if ($missing -ne [IntPtr]::Zero) {
            [void][ContourCompatibility.Native]::FreeLibrary($missing)
            throw 'Unexpected missing-library fixture.'
        }
    } finally { [void][ContourCompatibility.Native]::FreeLibrary($kernel) }
}
function Checked-Path([string]$relative) {
    # Inventory paths are package-relative ASCII paths, not arbitrary input.
    if ($relative -notmatch '^[A-Za-z0-9._/-]+$' -or $relative.StartsWith('/') -or ($relative.Split('/') -contains '..') -or ($relative.Split('/') -contains '.')) { throw 'Invalid package path.' }
    $path = Join-Path $root ($relative.Replace('/','\'))
    if (![IO.Path]::GetFullPath($path).StartsWith(([IO.Path]::GetFullPath($root).TrimEnd('\')+'\'),[StringComparison]::OrdinalIgnoreCase)) { throw 'Package path escaped root.' }
    return $path
}
$entries = @{}
foreach ($entry in $manifest.binaries) {
    $relative = [string]$entry.path
    $null = Checked-Path $relative
    if ($entries.ContainsKey($relative) -or $entry.sha256 -notmatch '^[0-9a-f]{64}$') { throw 'Invalid binary inventory entry.' }
    $entries[$relative] = $entry
}
foreach ($required in @('Contour.exe','ContourRouteHost.exe','ContourQrCameraHost.exe')) {
    if (!$entries.ContainsKey($required)) { throw 'Missing mandatory inventory entry.' }
}
$handles = @{}
$results = New-Object System.Collections.ArrayList
try {
    foreach ($entry in $manifest.binaries) {
        $relative = [string]$entry.path
        $path = Checked-Path $relative
        $issues = New-Object System.Collections.ArrayList
        $adjacent = New-Object System.Collections.ArrayList
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
            [void]$issues.Add('binary missing')
        } elseif ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $entry.sha256) {
            [void]$issues.Add('binary hash mismatch')
        } else {
            foreach ($import in $entry.imports) {
                $dll = [string]$import.dll
                if ($dll -notmatch '^[A-Za-z0-9_.-]+\.dll$') { throw 'Invalid import name.' }
                # Private packaged libraries are never loaded by this diagnostic.
                $parent = [IO.Path]::GetDirectoryName($relative.Replace('/','\'))
                $side = if ($parent) { ($parent.Replace('\','/')+'/'+$dll) } else { $dll }
                if ($entries.ContainsKey($side)) {
                    [void]$adjacent.Add($dll)
                    continue
                }
                if (!$handles.ContainsKey($dll)) {
                    # LOAD_LIBRARY_SEARCH_SYSTEM32: no current-directory or PATH fallback.
                    $handles[$dll] = [ContourCompatibility.Native]::LoadLibraryExW($dll,[IntPtr]::Zero,0x800)
                }
                $handle = $handles[$dll]
                if ($handle -eq [IntPtr]::Zero) {
                    [void]$issues.Add("$dll : system library unavailable")
                    continue
                }
                foreach ($symbol in $import.symbols) {
                    if ($null -ne $symbol.ordinal) {
                        $ord = [int]$symbol.ordinal
                        if ($ord -lt 1 -or $ord -gt 65535) { throw 'Invalid ordinal.' }
                        $address = [ContourCompatibility.Native]::GetOrdinal($handle,[IntPtr]$ord)
                        $label = "#$ord"
                    } else {
                        $label = [string]$symbol.name
                        if (!$label -or $label.Length -gt 1024 -or $label -match '[\x00-\x1f]') { throw 'Invalid name.' }
                        $address = [ContourCompatibility.Native]::GetName($handle,$label)
                    }
                    if ($address -eq [IntPtr]::Zero) { [void]$issues.Add("$dll !$label : unavailable") }
                }
            }
        }
        [void]$results.Add([pscustomobject]@{binary=$relative;subsystem=$entry.subsystem_version;issues=@($issues);adjacent_not_loaded=@($adjacent)})
    }
} finally {
    foreach ($h in $handles.Values) { if ($h -ne [IntPtr]::Zero) { [void][ContourCompatibility.Native]::FreeLibrary($h) } }
}
$report = [pscustomobject]@{
    schema=1
    runtime_reported_windows_version=[Environment]::OSVersion.Version.ToString()
    scope='Direct static imports and package integrity only; does not verify delay-load, dynamic APIs, private DLL exports, transitive dependency, runtime or driver compatibility. No program or package DLL was started.'
    binaries=@($results)
}
$report | ConvertTo-Json -Depth 8
if ($RequireCore) {
    $bad = @($results | Where-Object { $_.binary -in @('Contour.exe','ContourRouteHost.exe','ContourQrCameraHost.exe','Modules/dpi/ciadpi.exe') -and $_.issues.Count -gt 0 })
    if ($bad.Count -gt 0) { throw 'Core static import preflight failed.' }
}
