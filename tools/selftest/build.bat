@echo off
rem AOEII-WXR - build the self test launcher (Win32, no dependencies).
setlocal
set SRC=%~dp0
set OUT=%SRC%out
set VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat
if not exist "%VCVARS%" ( echo ERROR: vcvarsall.bat missing & exit /b 1 )
if not exist "%OUT%" mkdir "%OUT%"
call "%VCVARS%" x86 >nul
pushd "%OUT%"
cl /nologo /O2 /MT /W4 /EHsc /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DWIN32_LEAN_AND_MEAN "%SRC%wxr_selftest.cpp" /Fe:aoe2wxr_selftest.exe /link /MACHINE:X86 user32.lib ws2_32.lib
if errorlevel 1 ( popd & echo ERROR: build failed & exit /b 1 )
popd
echo === built %OUT%\aoe2wxr_selftest.exe
