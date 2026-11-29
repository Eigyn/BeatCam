@echo off
rem Builds BeatCam: build\libbeatcam.so, and the unstripped copy in build\debug.
rem   build.cmd          build what changed
rem   build.cmd -clean   delete the build folder first
setlocal
set "PS=powershell"
where pwsh >nul 2>nul && set "PS=pwsh"
"%PS%" -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build.ps1" %*
set "CODE=%ERRORLEVEL%"
echo.
if "%CODE%"=="0" (
    echo Build finished: %~dp0build\libbeatcam.so
) else (
    echo Build failed with exit code %CODE%.
)
rem Keep the window open when started by double-click.
echo %cmdcmdline% | findstr /i /c:"%~nx0" >nul && pause
exit /b %CODE%
