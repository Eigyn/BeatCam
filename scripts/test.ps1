# Builds the logic tests as an Android executable and runs them on the connected Quest.
# Set $env:ADB if adb is not on PATH.
Set-Location "$PSScriptRoot/.."
$adb = $env:ADB ?? 'adb'
& cmake --build ./build --target beatcam-tests
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $adb push build/beatcam-tests /data/local/tmp/beatcam-tests | Out-Null
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $adb shell "chmod +x /data/local/tmp/beatcam-tests && /data/local/tmp/beatcam-tests"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$PSScriptRoot/../tests/RuntimeChecks.ps1"
exit $LASTEXITCODE
