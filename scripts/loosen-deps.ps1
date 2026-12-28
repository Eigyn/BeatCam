# Run after `qpm qmod zip`, which regenerates mod.json. Players often have newer compatible libraries, and MBF
# refuses to install over an exact pin, so "=x.y.z" becomes "^x.y.z".
Set-Location "$PSScriptRoot/.."
$ErrorActionPreference = 'Stop'

$manifest = Get-Content mod.json -Raw | ConvertFrom-Json
if ($manifest -isnot [System.Management.Automation.PSCustomObject] -or -not $manifest.id) {
    throw "mod.json is not a mod manifest; not touching BeatCam.qmod"
}
foreach ($dependency in $manifest.dependencies) {
    if ($dependency.version.StartsWith('=')) {
        $dependency.version = '^' + $dependency.version.Substring(1)
    }
}
$manifest | ConvertTo-Json -Depth 10 | Set-Content mod.json -Encoding utf8NoBOM

Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::Open((Resolve-Path BeatCam.qmod), [System.IO.Compression.ZipArchiveMode]::Update)
try {
    $old = $archive.GetEntry('mod.json')
    if ($old) { $old.Delete() }
    [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, (Resolve-Path mod.json), 'mod.json') | Out-Null
} finally {
    $archive.Dispose()
}
Write-Host "Loosened dependency ranges in BeatCam.qmod"
