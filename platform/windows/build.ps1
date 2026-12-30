<#
.SYNOPSIS
  Build the native vPod Windows host (vpod-win.exe).
  Requires CMake 3.20+ and Visual Studio Build Tools (MSVC) or MinGW-w64.
#>
param(
    [string]$BuildType = "Release",
    [switch]$BuildRunner,
    [switch]$StoreBuild
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$out = Join-Path $here ".build"

$runnerFlag = if ($BuildRunner) { "-DVPOD_BUILD_RUNNER=ON" } else { "-DVPOD_BUILD_RUNNER=OFF" }
$storeFlag  = if ($StoreBuild)  { "-DVPOD_STORE_BUILD=ON" }  else { "-DVPOD_STORE_BUILD=OFF" }
cmake -S $here -B $out -DCMAKE_BUILD_TYPE=$BuildType $runnerFlag $storeFlag
cmake --build $out --config $BuildType
Write-Host "Built vPod Windows host in $out"
