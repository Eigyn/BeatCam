# Runs after `qpm qmod zip` (which regenerates mod.json) and rewrites the manifest inside the .qmod.
# The build pins each library to the 1.40.8 core-mod version, the oldest any setup has. Players often
# have newer compatible releases (custom-types 0.18.4, paper2_scotland2 4.8.0), and an exact pin makes
# MBF refuse to install, so "=x.y.z" becomes "^x.y.z". Same as StandaloneStreamChat's loosen-deps.ps1.
Set-Location "$PSScriptRoot/.."

$manifest = Get-Content mod.json -Raw | ConvertFrom-Json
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
