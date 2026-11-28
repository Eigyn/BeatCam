# Streams BeatCam and crash lines from the connected Quest's logcat.
# Set $env:ADB if adb is not on PATH.
$adb = $env:ADB ?? 'adb'
& $adb logcat -c
& $adb logcat | Select-String -Pattern 'beatcam|DEBUG|AndroidRuntime' -CaseSensitive:$false
