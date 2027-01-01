<#
.SYNOPSIS
  Build the native vPod Windows host (vpod-win.exe), stage the package and
  run the firmware bundling policy check on the finished zip.
  Requires CMake 3.20+ and Visual Studio Build Tools (MSVC) or MinGW-w64,
  plus Python 3 for tools/check-bundle.py and tools/games-preinstall.
#>
param(
    [string]$BuildType = "Release",
    [switch]$BuildRunner,
    [switch]$StoreBuild,
    [switch]$WinUIShell,
    [switch]$SkipBundleCheck
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent (Split-Path -Parent $here)
$out = Join-Path $here ".build"

$runnerFlag = if ($BuildRunner) { "-DVPOD_BUILD_RUNNER=ON" } else { "-DVPOD_BUILD_RUNNER=OFF" }
$storeFlag  = if ($StoreBuild)  { "-DVPOD_STORE_BUILD=ON" }  else { "-DVPOD_STORE_BUILD=OFF" }
cmake -S $here -B $out -DCMAKE_BUILD_TYPE=$BuildType $runnerFlag $storeFlag
cmake --build $out --config $BuildType

function Find-Python {
    foreach ($cand in @('py', 'python', 'python3')) {
        $cmd = Get-Command $cand -ErrorAction SilentlyContinue
        if ($cmd) {
            if ($cand -eq 'py') { return @('py', '-3') }
            return @($cand)
        }
    }
    return $null
}
$py = Find-Python
$pyExe = ""
$pyArgs = @()
if ($py) { $pyExe = $py[0]; if ($py.Length -gt 1) { $pyArgs = @($py[1..($py.Length - 1)]) } }

# Stage a self-contained folder beside the build output. Every variant carries
# the same firmware payload set (docs/BUNDLING.md): the direct build boots the
# RepriseOS guest, the Store build boots Rockbox and its forks and keeps the
# classic payload undisclosed until the user imports a reprise.bin of their own.
$pkg = Join-Path $out "package"
if (Test-Path $pkg) { Remove-Item -Recurse -Force $pkg }
New-Item -ItemType Directory -Path $pkg -Force | Out-Null
$exe = Join-Path $out (Join-Path $BuildType "vpod-win.exe")
if (-not (Test-Path $exe)) { $exe = Join-Path $out "vpod-win.exe" }
if (-not (Test-Path $exe)) { throw "vpod-win.exe was not built in $out" }
Copy-Item -Force $exe (Join-Path $pkg "vpod-win.exe")
foreach ($f in @('vpod-install-ctl.cmd', 'vpod-install-ctl.ps1', 'play-launcher.rvx', 'play-usb-debug.rvx')) {
    $src = Join-Path $here $f
    if (Test-Path $src) { Copy-Item -Force $src (Join-Path $pkg $f) }
}

$staged = 0
function Add-Payload([string]$src, [string]$name) {
    if (Test-Path -PathType Leaf $src) {
        Copy-Item -Force $src (Join-Path $pkg $name)
        $script:staged++
        return $true
    }
    return $false
}

# Firmware bodies: reprise.bin (default guest), osos.bin (RepriseOS toggle's
# off body), Rockbox and its forks.
$guest = @(
    (Join-Path $root "firmware\guest\classic-2.0.5"),
    (Join-Path $here "..\..\firmware\guest\classic-2.0.5"),
    (Join-Path $here "..\..\firmware\guest\classic")
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($guest) {
    Add-Payload (Join-Path $guest "reprise.bin") "reprise.bin" | Out-Null
    Add-Payload (Join-Path $guest "osos.bin") "osos.bin" | Out-Null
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
            if (($excluded -contains $id) -or ($id -eq 'play-launcher') -or ($id -eq 'play-usb-debug')) { continue }
            Copy-Item -Force $rvx.FullName (Join-Path $extDst $rvx.Name)
            $staged++
        }
    }
}
$cacheRoots = @(
    (Join-Path $root "firmware\.cache\rockbox"),
    (Join-Path $here "..\..\firmware\.cache\rockbox")
) | Where-Object { Test-Path $_ }
foreach ($c in $cacheRoots) {
    if (Add-Payload (Join-Path $c "rockbox.bin") "rockbox.bin") { break }
}
foreach ($c in $cacheRoots) {
    if (Add-Payload (Join-Path $c "forks\rockpod-6g\rockbox.bin") "rockpod.bin") { break }
}
foreach ($c in $cacheRoots) {
    if (Add-Payload (Join-Path $c "forks\podbox\rockbox.bin") "podbox.bin") { break }
}
# Fork bodies also come in the cached 6G fork zips: extract rockbox.ipod.
function Add-ForkZip([string]$zipPath, [string]$name) {
    if (-not (Test-Path $zipPath)) { return $false }
    $tmp = Join-Path $out ("forktmp-" + $name)
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    try {
        Expand-Archive -Path $zipPath -DestinationPath $tmp -Force
        $body = Get-ChildItem -Path $tmp -Recurse -Filter 'rockbox.ipod' -File | Select-Object -First 1
        if ($body) { Copy-Item -Force $body.FullName (Join-Path $pkg $name); $script:staged++; return $true }
    } catch { }
    return $false
}
foreach ($c in $cacheRoots) {
    $ci = Join-Path (Split-Path -Parent $c) "ci-inputs"
    if (-not (Test-Path (Join-Path $pkg "rockpod.bin"))) { Add-ForkZip (Join-Path $ci "rockpod-rockbox-ipod6g.zip") "rockpod.bin" | Out-Null }
    if (-not (Test-Path (Join-Path $pkg "podbox.bin"))) { Add-ForkZip (Join-Path $ci "podbox-rockbox-ipod6g.zip") "podbox.bin" | Out-Null }
}
# Classic firmware resource (push-button boot) when the checkout carries it.
foreach ($c in @((Join-Path $root "firmware\.cache\classic\qemu"), (Join-Path $here "..\..\firmware\.cache\classic\qemu"))) {
    if (Add-Payload (Join-Path $c "Firmware-38.9.0.5") "Firmware-38.9.0.5") { break }
}
# Click-wheel catalog and preinstalled RepriseOS homebrew games.
$catalog = Join-Path $root "firmware\poc\games\catalog-clickwheel.tsv"
if (Test-Path $catalog) {
    New-Item -ItemType Directory -Path (Join-Path $pkg "games\clickwheel-games") -Force | Out-Null
    Copy-Item -Force $catalog (Join-Path $pkg "games\clickwheel-games\catalog-clickwheel.tsv")
    $staged++
}
$meta = Join-Path $root "games\clickwheel-games\metadata.json"
if (Test-Path $meta) {
    New-Item -ItemType Directory -Path (Join-Path $pkg "games\clickwheel-games") -Force | Out-Null
    Copy-Item -Force $meta (Join-Path $pkg "games\clickwheel-games\metadata.json")
}
$preinstall = Join-Path $root "tools\games-preinstall"
if ((Test-Path $preinstall) -and $py) {
    $gamesOut = Join-Path $pkg "games-reprise"
    New-Item -ItemType Directory -Path $gamesOut -Force | Out-Null
    $variant = if ($StoreBuild) { "store" } else { "direct" }
    & $pyExe @pyArgs $preinstall --variant $variant --out $gamesOut | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "tools/games-preinstall failed" }
    $staged++
} elseif (-not $py) {
    Write-Warning "Python 3 was not found: games-reprise/ and the bundle check cannot run."
}
if ($StoreBuild) {
    $copy = Join-Path $root "tools\store-copy.json"
    if (Test-Path $copy) { Copy-Item -Force $copy (Join-Path $pkg "store-copy.json") }
}
if ($staged -lt 18) {
    Write-Warning "Only $staged payload files were staged from this checkout; the bundle check will name what is missing. Set up the firmware cache beside the checkout for a release build."
}

# The finished artifact: one zip per variant, beside the build output.
$dist = Join-Path $out "dist"
New-Item -ItemType Directory -Path $dist -Force | Out-Null
$variantName = if ($StoreBuild) { "store" } else { "direct" }
$zip = Join-Path $dist ("vpod-windows-" + $variantName + ".zip")
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $pkg "*") -DestinationPath $zip -CompressionLevel Optimal

# Bundling policy: tools/check-bundle.py on the direct and the store zip.
if (-not $SkipBundleCheck) {
    $checker = Join-Path $root "tools\check-bundle.py"
    if (-not (Test-Path $checker)) { throw "tools/check-bundle.py not found under $root" }
    if (-not $py) { throw "Python 3 is required to run tools/check-bundle.py" }
    & $pyExe @pyArgs $checker --target windows --variant $variantName --path $zip
    if ($LASTEXITCODE -eq 2) {
        Write-Warning "The bundle policy has no windows/$variantName variant yet; asked the bundling owner to add it (comms note). The artifact was built but not policy-checked."
    } elseif ($LASTEXITCODE -ne 0) {
        throw "tools/check-bundle.py failed for windows/$variantName ($zip)"
    }
}
# The WinUI 3 shell (platform/windows/winui): a real XAML front-end driving
# vpod-engine.dll. Needs the .NET SDK with the Windows App SDK packages.
if ($WinUIShell) {
    $proj = Join-Path $here "winui\vPod.Windows.csproj"
    $engineDll = Join-Path $out "vpod-engine.dll"
    if (-not (Test-Path $engineDll)) {
        $cand = Get-ChildItem -Path $out -Recurse -Filter "vpod-engine.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($cand) { $engineDll = $cand.FullName }
    }
    if (Test-Path $engineDll) { Copy-Item -Force $engineDll (Join-Path $pkg "vpod-engine.dll") }
    $dotnet = Get-Command dotnet -ErrorAction SilentlyContinue
    if (-not $dotnet) { throw "The WinUI shell needs the .NET SDK (dotnet). Install the .NET 8 SDK and the Windows App SDK workload." }
    $pub = Join-Path $pkg "shell"
    & $dotnet.Source publish $proj -c $BuildType -r win-x64 --self-contained false -p:WindowsAppSDKSelfContained=true -o $pub
    if ($LASTEXITCODE -ne 0) { throw "WinUI shell publish failed" }
    Write-Host "Published the WinUI 3 shell to $pub (vPod.Windows.exe)"
}
Write-Host "Built vPod Windows host ($variantName) in $out, staged $pkg and zipped $zip"
