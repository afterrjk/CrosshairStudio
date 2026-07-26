@echo off
setlocal
set "INSTALLER_ROOT=%~dp0"
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "$code = Get-Content -Raw -Encoding UTF8 ($env:INSTALLER_ROOT + 'build_installer.ps1'); & ([scriptblock]::Create($code))"
exit /b %ERRORLEVEL%
