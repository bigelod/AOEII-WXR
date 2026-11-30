@echo off
rem AOEII-WXR - build the launcher (Win32, no dependencies).
rem Output: tools\launcher\out\aoe2wxr_launcher.exe

setlocal
set SRC=%~dp0
set OUT=%SRC%out

set VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat
if not exist "%VCVARS%" (
  echo ERROR: vcvarsall.bat not found at:
  echo   %VCVARS%
  exit /b 1
)
if not exist "%OUT%" mkdir "%OUT%"

call "%VCVARS%" x86 >nul
if errorlevel 1 (
  echo ERROR: vcvarsall x86 failed
  exit /b 1
)

pushd "%OUT%"
cl /nologo /O2 /MT /W4 /EHsc /DNDEBUG /D_CRT_SECURE_NO_WARNINGS ^
   /DWIN32_LEAN_AND_MEAN "%SRC%wxr_launcher.cpp" ^
   /Fe:aoe2wxr_launcher.exe ^
   /link /MACHINE:X86 user32.lib gdi32.lib
if errorlevel 1 (
  popd
  echo ERROR: build failed
  exit /b 1
)
popd

echo.
echo === built %OUT%\aoe2wxr_launcher.exe
echo Put it in the Age of Empires II install root (beside empires2.exe).
