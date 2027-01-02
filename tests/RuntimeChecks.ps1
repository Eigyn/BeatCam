# Runs the shipped method bodies, cut out of the sources by the markers below, against stand-ins for the platform.
$ErrorActionPreference = 'Stop'
Set-Location "$PSScriptRoot/.."

function Get-SourcePart([string]$source, [string]$from, [string]$to) {
    $start = $source.IndexOf($from, [StringComparison]::Ordinal)
    if ($start -lt 0) { throw "Runtime check source marker missing: $from" }
    $end = $source.IndexOf($to, $start + $from.Length, [StringComparison]::Ordinal)
    if ($end -lt 0) { throw "Runtime check source marker missing: $to" }
    $source.Substring($start, $end - $start)
}

$recording = Get-Content src/Recording.cpp -Raw
$xr = Get-Content src/XrCapture.cpp -Raw
$studio = Get-Content src/Studio.cpp -Raw
$ui = Get-Content include/UiKit.hpp -Raw
$parts = @{
    AUDIO_METHODS = (Get-SourcePart $recording '    void Recording::SetPaused' '    void Recording::SetGameAudioDelay') +
                    (Get-SourcePart $recording '    void Recording::PushMicrophone' '    void Recording::EndVideoInput') +
                    (Get-SourcePart $recording '    void Recording::FeedAudio' '    void Recording::DropAudio') +
                    (Get-SourcePart $recording '    void Recording::Write(' '    void Recording::Finish')
    XR_TYPES = Get-SourcePart $xr 'namespace {' 'namespace Qamera2::XrCapture'
    XR_STATE = Get-SourcePart $xr 'namespace Qamera2::XrCapture' '        Image Draw('
    XR_HOOK = Get-SourcePart $xr '    MAKE_HOOK_NO_CATCH(EndFrame' '    namespace {'
    STORE = (Get-Content src/CameraStore.cpp -Raw).Replace('#include "logging.hpp"', '')
    JSON = (Get-Content src/JsonFile.cpp -Raw).Replace('#include "logging.hpp"', '')
    IMPORT = Get-SourcePart (Get-Content src/Config.cpp -Raw) '    void ImportData' '    Config LoadConfig'
    STUDIO_EDITS = Get-SourcePart $studio '        bool Save()' '        // ---- Scripts'
    STUDIO_EXIT = Get-SourcePart $studio '        void EndSession()' '        // ---- Entering'
    CHOICE = $ui.Substring($ui.IndexOf('    inline void Choice'), $ui.LastIndexOf('}') - $ui.IndexOf('    inline void Choice'))
}
$source = Get-Content "$PSScriptRoot/RuntimeChecks.cpp.in" -Raw
foreach ($part in $parts.GetEnumerator()) { $source = $source.Replace("@$($part.Key)@", $part.Value) }
if ($source -match '@[A-Z_]+@') { throw 'Unexpanded runtime check template marker' }
$output = Join-Path (Get-Location) 'build/runtime-checks'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$generated = Join-Path $output 'RuntimeChecks.cpp'
Set-Content -LiteralPath $generated -Value $source -Encoding utf8NoBOM
$ndk = (Get-Content ndkpath.txt -Raw).Trim()
$compiler = Join-Path $ndk 'toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android29-clang++.cmd'
& $compiler -std=c++23 -static-libstdc++ -Iinclude -Iextern/includes $generated src/CameraConfig.cpp src/Scenes.cpp src/MovementScript.cpp -o "$output/qamera2-runtime-tests"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$adb = $env:ADB ?? 'adb'
& $adb push "$output/qamera2-runtime-tests" /data/local/tmp/qamera2-runtime-tests
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $adb shell 'chmod +x /data/local/tmp/qamera2-runtime-tests && /data/local/tmp/qamera2-runtime-tests'
exit $LASTEXITCODE
