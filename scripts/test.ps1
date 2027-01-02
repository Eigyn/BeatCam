# Set $env:ADB if adb is not on PATH.
Set-Location "$PSScriptRoot/.."
$adb = $env:ADB ?? 'adb'
& cmake --build ./build --target qamera2-tests
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $adb push build/qamera2-tests /data/local/tmp/qamera2-tests | Out-Null
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $adb shell "chmod +x /data/local/tmp/qamera2-tests && /data/local/tmp/qamera2-tests"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$PSScriptRoot/../tests/RuntimeChecks.ps1"
exit $LASTEXITCODE
