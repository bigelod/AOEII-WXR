@echo off
rem AOEII-WXR - build the InputAPI test tool.
rem
rem Win32 only: the container is a 32-bit Windows, and this has to run beside a
rem 32-bit game. /MT so there is no redistributable to install on the headset.
rem
rem Usage:  tools\input_test\build.bat
rem Output: tools\input_test\out\wxr_input_test.exe

setlocal
set ROOT=%~dp0..\..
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
   /DWIN32_LEAN_AND_MEAN "%SRC%wxr_input_test.cpp" ^
   /Fe:wxr_input_test.exe ^
   /link /MACHINE:X86 user32.lib gdi32.lib ws2_32.lib
if errorlevel 1 (
  popd
  echo ERROR: build failed
  exit /b 1
)
popd

echo.
echo === built %OUT%\wxr_input_test.exe
echo Copy it into the container, run it, then switch to the game and press F1.
