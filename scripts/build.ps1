# Builds libbeatcam.so (stripped in build/, unstripped in build/debug/).
Param([Switch]$clean)

Set-Location "$PSScriptRoot/.."

if ($clean -and (Test-Path build)) { Remove-Item build -Recurse -Force }
if (-not (Test-Path extern.cmake)) {
    & qpm restore
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

& cmake -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo . -B build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& cmake --build ./build
exit $LASTEXITCODE
