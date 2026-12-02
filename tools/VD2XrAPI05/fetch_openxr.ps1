# Fetch the pinned OpenXR loader package (headers + x64 openxr_loader.lib/.dll).
# Run this once before opening the solution.
$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Version = "1.1.65"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Dest = Join-Path $Root "external"
$Header = Join-Path $Dest "openxr\include\openxr\openxr.h"

if (Test-Path $Header) {
    Write-Host "OpenXR SDK already present at $Dest\openxr"
    exit 0
}

New-Item -ItemType Directory -Force -Path $Dest | Out-Null
$Nupkg = Join-Path $Dest "OpenXR.Loader.$Version.nupkg"
$Zip = Join-Path $Dest "OpenXR.Loader.$Version.zip"

if (-not (Test-Path $Nupkg)) {
    $Url = "https://github.com/KhronosGroup/OpenXR-SDK/releases/download/release-$Version/OpenXR.Loader.$Version.nupkg"
    Write-Host "Downloading $Url"
    Invoke-WebRequest -Uri $Url -OutFile $Nupkg
}

# Expand-Archive refuses .nupkg by extension, so stage a .zip copy.
Copy-Item -Path $Nupkg -Destination $Zip -Force
Expand-Archive -Path $Zip -DestinationPath (Join-Path $Dest "openxr") -Force
Remove-Item -Path $Zip -Force

if (-not (Test-Path $Header)) {
    throw "OpenXR SDK extraction failed: $Header not found"
}

Write-Host "OpenXR SDK ready at $Dest\openxr"
Write-Host "  include: $Dest\openxr\include"
Write-Host "  lib:     $Dest\openxr\native\x64\release\lib\openxr_loader.lib"
Write-Host "  dll:     $Dest\openxr\native\x64\release\bin\openxr_loader.dll"
