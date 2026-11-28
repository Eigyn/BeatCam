# Pushes the built mod to the connected Quest and restarts Beat Saber.
# Set $env:ADB if adb is not on PATH.
Param([Switch]$useDebug)

Set-Location "$PSScriptRoot/.."
$adb = $env:ADB ?? 'adb'
$so = $useDebug ? 'build/debug/libbeatcam.so' : 'build/libbeatcam.so'
if (-not (Test-Path $so)) { Write-Error "$so not found; run scripts/build.ps1 first."; exit 1 }

& $adb push $so /sdcard/ModData/com.beatgames.beatsaber/Modloader/mods/libbeatcam.so
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $adb shell am force-stop com.beatgames.beatsaber
# The launcher activity name has changed between game versions, so ask the device.
$activity = & $adb shell cmd package resolve-activity --brief com.beatgames.beatsaber | Select-Object -Last 1
& $adb shell am start -n $activity
exit $LASTEXITCODE
