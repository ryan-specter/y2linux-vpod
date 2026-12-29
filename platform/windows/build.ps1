<#
.SYNOPSIS
  Build the native vPod Windows host (vpod-win.exe).
  Requires CMake 3.20+ and Visual Studio Build Tools (MSVC) or MinGW-w64.
#>
param(
    [string]$BuildType = "Release",
    [switch]$BuildRunner
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$out = Join-Path $here ".build"

$runnerFlag = if ($BuildRunner) { "-DVPOD_BUILD_RUNNER=ON" } else { "-DVPOD_BUILD_RUNNER=OFF" }
cmake -S $here -B $out -DCMAKE_BUILD_TYPE=$BuildType $runnerFlag
cmake --build $out --config $BuildType
Write-Host "Built vPod Windows host in $out"
