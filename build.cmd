@echo off
rem Builds Qamera2 and packages it as Qamera2.qmod in this folder, through the "qmod" script in
rem qpm.json. The library is also left in build\, and an unstripped copy in build\debug.
rem   build.cmd          build what changed
rem   build.cmd -clean   delete the build folder first
setlocal
cd /d "%~dp0"
if /i "%~1"=="-clean" if exist build rmdir /s /q build
qpm s qmod
set "CODE=%ERRORLEVEL%"
echo.
if "%CODE%"=="0" (
    echo Build finished: %~dp0Qamera2.qmod
) else (
    echo Build failed with exit code %CODE%.
)
rem Keep the window open when started by double-click.
echo %cmdcmdline% | findstr /i /c:"%~nx0" >nul && pause
exit /b %CODE%
