@echo off
rem Removes FC6 RTGI. Pass the Far Cry 6 folder if it is not found automatically: Uninstall.bat -GameDir "D:\Games\Far Cry 6"
set "PS=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if exist "%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe" set "PS=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
"%PS%" -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" -Uninstall %*
