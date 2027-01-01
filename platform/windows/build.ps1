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

# Stage a self-contained folder beside the build output. Direct builds carry
# firmware, extensions, the play launcher and game metadata; Store builds carry
# no proprietary Apple firmware, extensions or games and use manual zip imports.
$pkg = Join-Path $out "package"
if (Test-Path $pkg) { Remove-Item -Recurse -Force $pkg }
New-Item -ItemType Directory -Path $pkg -Force | Out-Null
$exe = Join-Path $out (Join-Path $BuildType "vpod-win.exe")
if (-not (Test-Path $exe)) { $exe = Join-Path $out "vpod-win.exe" }
if (Test-Path $exe) { Copy-Item -Force $exe (Join-Path $pkg "vpod-win.exe") }
foreach ($f in @('vpod-install-ctl.cmd', 'vpod-install-ctl.ps1', 'play-launcher.rvx')) {
    $src = Join-Path $here $f
    if (Test-Path $src) { Copy-Item -Force $src (Join-Path $pkg $f) }
}
$meta = Join-Path $here ("..\..\games\clickwheel-games\metadata.json")
if (Test-Path $meta) {
    $metaDir = Join-Path $pkg "games\clickwheel-games"
    New-Item -ItemType Directory -Path $metaDir -Force | Out-Null
    Copy-Item -Force $meta (Join-Path $metaDir "metadata.json")
}
if (-not $StoreBuild) {
    $guest = Join-Path $here ("..\..\firmware\guest\classic-2.0.5")
    $staged = 0
    foreach ($f in @('reprise.bin', 'osos.bin')) {
        $src = Join-Path $guest $f
        if (Test-Path $src) { Copy-Item -Force $src (Join-Path $pkg $f); $staged++ }
    }
    $extSrc = Join-Path $guest "extensions"
    if (Test-Path $extSrc) {
        $extDst = Join-Path $pkg "extensions"
        New-Item -ItemType Directory -Path $extDst -Force | Out-Null
        $excluded = @()
        $exPath = Join-Path $here "excluded-extensions.txt"
        if (Test-Path $exPath) {
            $excluded = @(Get-Content $exPath | Where-Object { $_ -and -not $_.StartsWith('#') })
        }
        foreach ($rvx in @(Get-ChildItem -Path $extSrc -Filter '*.rvx' -File)) {
            $id = [System.IO.Path]::GetFileNameWithoutExtension($rvx.Name)
            if (($excluded -contains $id) -or ($id -eq 'play-launcher')) { continue }
            Copy-Item -Force $rvx.FullName (Join-Path $extDst $rvx.Name)
            $staged++
        }
    }
    $rb = Join-Path $here ("..\..\firmware\.cache\rockbox\rockbox.bin")
    if (Test-Path $rb) { Copy-Item -Force $rb (Join-Path $pkg "rockbox.bin"); $staged++ }
    $rp = Join-Path $here ("..\..\firmware\.cache\rockbox\forks\rockpod-6g\rockbox.bin")
    if (Test-Path $rp) { Copy-Item -Force $rp (Join-Path $pkg "rockpod.bin"); $staged++ }
    if ($staged -lt 2) {
        Write-Warning "Direct package is missing reprise.bin/osos.bin in this checkout; set VPOD_DATA_DIR to a folder holding them."
    }
}
Write-Host "Built vPod Windows host in $out and staged package in $pkg"
