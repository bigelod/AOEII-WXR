@echo off
rem Launch VD2XrAPI05 in a console window of its own, so it gets a taskbar
rem button the user can close. Extra arguments are passed through.
setlocal
set EXE=%~dp0bin\x64\Release\VD2XrAPI05.exe
if not exist "%EXE%" (
  echo "%EXE%" not found. Run build.ps1 first.
  exit /b 1
)
start "VD2XrAPI05" "%EXE%" -log "%~dp0VD2XrAPI05.log" %*
endlocal
