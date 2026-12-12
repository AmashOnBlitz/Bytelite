@echo off
REM For VS Developer Command Prompt (or any cmd): just calls the PowerShell script.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build-installer.ps1" %*
