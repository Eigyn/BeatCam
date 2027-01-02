# Set $env:ADB if adb is not on PATH.
$adb = $env:ADB ?? 'adb'
& $adb logcat -c
& $adb logcat | Select-String -Pattern 'qamera2|DEBUG|AndroidRuntime' -CaseSensitive:$false
