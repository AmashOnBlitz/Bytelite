@echo off
REM Double-click me (or run BUILD.cmd). Builds the compiler and ALL installers.
REM Results: installer\output\  (Setup .exe + .msix)
cd /d "%~dp0"
set "PSModulePath="
powershell -NoProfile -ExecutionPolicy Bypass -File "installer\build-installer.ps1" %*
if errorlevel 1 (echo. & echo BUILD FAILED - read the red text above) else (echo. & echo BUILD OK - see installer\output)
pause