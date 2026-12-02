# Build VD2XrAPI05.sln x64 Release with the installed Visual Studio.
$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"

if (-not (Test-Path $Vswhere)) {
    throw "vswhere.exe not found. Install Visual Studio 2022 with Desktop development with C++."
}

$Install = & $Vswhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath
if (-not $Install) {
    throw "No Visual Studio installation with MSBuild was found."
}

$MSBuild = Join-Path $Install "MSBuild\Current\Bin\MSBuild.exe"
if (-not (Test-Path $MSBuild)) {
    $MSBuild = Join-Path $Install "MSBuild\Current\Bin\amd64\MSBuild.exe"
}
if (-not (Test-Path $MSBuild)) {
    throw "MSBuild.exe not found under $Install"
}

& (Join-Path $Root "fetch_openxr.ps1")

Write-Host "Using $MSBuild"
& $MSBuild (Join-Path $Root "VD2XrAPI05.sln") /m /p:Configuration=Release /p:Platform=x64

if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

Write-Host ""
Write-Host "Built: $Root\bin\x64\Release\VD2XrAPI05.exe"
