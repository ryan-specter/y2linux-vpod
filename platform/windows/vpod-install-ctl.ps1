# vpod-install-ctl.ps1: Get More catalog and installer for the Windows host.
#
# The same verbs and rules as the macOS/Linux vpod-install-ctl:
#   --list all                 kind<TAB>id<TAB>name<TAB>version<TAB>bytes<TAB>state
#   --stage KIND ID            download an item (and what it needs) into staged\
#   --remove KIND ID           stage a removal
#   --apply DIR                install staged items into the folder drive DIR
#   --pending                  id<TAB>kind<TAB>action<TAB>name of staged items
#   --inspect-file PATH        check a local zip/.ipg game bundle (unencrypted)
#   --install-file PATH        stage a local zip/.ipg game bundle for --apply
#
# Environment: VPOD_DATA_DIR (staging/cache; default %LOCALAPPDATA%\vPod),
# VPOD_DISK (the folder drive). Y2-only and host-provided extensions are
# hidden. Kept compatible with Windows PowerShell 5.1.

param(
    [Parameter(Position = 0)][string]$Verb,
    [Parameter(Position = 1)][string]$A1,
    [Parameter(Position = 2)][string]$A2
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

$StoreMode = ($env:VPOD_STORE_BUILD -eq '1')
$DataDir = $env:VPOD_DATA_DIR
if (-not $DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'vPod' }
$StageDir = Join-Path $DataDir 'staged'
$CacheDir = Join-Path $DataDir 'install-cache'
$CacheFile = Join-Path $CacheDir 'catalog-v3.json'

$Excluded = @(
    'wifi', 'bluetooth', 'y2-radio', 'y2-tvout', 'usb-sync-charge', 'youtube-music',
    'power-off', 'reprise-update', 'ext-diag', 'extension-manager', 'voice-memos',
    'usb-debug', 'iap-auth-bypass', 'battery-percentage'
)
$ExtBase = 'https://raw.githubusercontent.com/RepriseOS/extensions/catalog/'
$ExtCatalog = $env:VPOD_REPRISE_EXT_CATALOG
if (-not $ExtCatalog) { $ExtCatalog = $ExtBase + 'catalog-v2.json' }
$HbCatalog = $env:VPOD_REPRISE_HB_CATALOG
if (-not $HbCatalog) { $HbCatalog = 'https://raw.githubusercontent.com/RepriseOS/homebrew/catalog/catalog-v1.json' }
$OwnBase = 'https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages/'
$OwnCatalog = $env:VPOD_OWN_CATALOG
if (-not $OwnCatalog) { $OwnCatalog = $OwnBase + 'catalog-v1.json' }
$GamesRepo = $env:VPOD_GAMES_REPO
if (-not $GamesRepo) { $GamesRepo = 'https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main' }
$GamesRepo = $GamesRepo.TrimEnd('/')
$ClickwheelCatalog = $env:VPOD_CLICKWHEEL_CATALOG
if (-not $ClickwheelCatalog) { $ClickwheelCatalog = $GamesRepo + '/firmware/poc/games/catalog-clickwheel.tsv' }

$GameManifestKeys = @(
    'BuildID', 'BuildIdentifier', 'DRM', 'DRMLevel', 'Digest', 'ExecutablePath', 'Files',
    'GUID', 'HeapSize', 'LaunchingArtwork', 'LocalizedNames', 'Name', 'Path', 'PlatformID',
    'PlatformVersion', 'Platforms', 'Size', 'UserDataPath', 'Verify', 'Version'
)

function Write-Out([string]$s) { [Console]::Out.WriteLine($s) }
function Fail([string]$msg) { Write-Out ("error`t" + $msg); exit 1 }
function Ensure-Dirs {
    if (-not (Test-Path $StageDir)) { New-Item -ItemType Directory -Path $StageDir -Force | Out-Null }
    if (-not (Test-Path $CacheDir)) { New-Item -ItemType Directory -Path $CacheDir -Force | Out-Null }
}
function Get-Sha([string]$path) {
    return (Get-FileHash -Algorithm SHA256 -Path $path).Hash.ToLower()
}
function Read-Text([string]$url) {
    try {
        if ($url -like 'file://*') { return Get-Content -Raw -Path ($url.Substring(7)) }
        $r = Invoke-WebRequest -UseBasicParsing -Uri $url -TimeoutSec 20
        return [System.Text.Encoding]::UTF8.GetString($r.RawContentStream.ToArray())
    } catch { return $null }
}
function Read-Json([string]$url) {
    $t = Read-Text $url
    if (-not $t) { return $null }
    try { return ($t | ConvertFrom-Json) } catch { return $null }
}
function Write-ProgressRecord([int]$percent, [string]$phase, [long]$done = -1, [long]$total = -1, [int]$eta = -1) {
    $path = $env:VPOD_PROGRESS_FILE
    if (-not $path) { return }
    try {
        $p = [Math]::Max(0, [Math]::Min(100, $percent))
        $tmp = $path + '.tmp'
        [System.IO.File]::WriteAllText($tmp, "$p`t$phase`t$done`t$total`t$eta`n", (New-Object System.Text.UTF8Encoding($false)))
        if (Test-Path $path) { Remove-Item -Force -Path $path -ErrorAction SilentlyContinue }
        Move-Item -Force -Path $tmp -Destination $path
    } catch {}
}

function Get-StoreDisplayName([string]$name) {
    if ($StoreMode -and $name -and $name.Trim().ToLower() -eq 'doom') { return 'Freedoom' }
    return $name
}

function Unwrap-NestedZipIfNeeded([string]$path, [string]$workDir) {
    try {
        $zip = [System.IO.Compression.ZipFile]::OpenRead($path)
        try {
            $hasManifest = $false
            $nested = New-Object System.Collections.Generic.List[object]
            foreach ($e in $zip.Entries) {
                $rel = $e.FullName.Replace('\', '/')
                if ($rel.EndsWith('/')) { continue }
                $parts = $rel.Split('/')
                if ($parts -contains '__MACOSX') { continue }
                if (-not (Test-SafeMember $rel)) { continue }
                $base = $parts[$parts.Length - 1].ToLower()
                if ($base -eq 'manifest.plist') { $hasManifest = $true; break }
                if ($base.EndsWith('.zip') -and $e.Length -le (128MB)) { [void]$nested.Add($e) }
            }
            if (-not $hasManifest -and $nested.Count -eq 1) {
                if (-not (Test-Path $workDir)) { New-Item -ItemType Directory -Path $workDir -Force | Out-Null }
                $inner = Join-Path $workDir '.nested.zip'
                $src = $nested[0].Open()
                $dst = [System.IO.File]::Create($inner)
                try {
                    $buf = New-Object byte[] 65536
                    [long]$copied = 0
                    while (($n = $src.Read($buf, 0, $buf.Length)) -gt 0) {
                        $copied += $n
                        if ($copied -gt (128MB)) { throw 'Nested game zip is larger than 128 MB.' }
                        $dst.Write($buf, 0, $n)
                    }
                } finally { $dst.Dispose(); $src.Dispose() }
                return $inner
            }
        } finally { $zip.Dispose() }
    } catch {}
    return $path
}

function Download-File([string]$url, [string]$dst) {
    if ($url -like 'file://*') { Copy-Item -Force -Path ($url.Substring(7)) -Destination $dst; Write-ProgressRecord 55 'VERIFYING'; return $true }
    if ($url -notlike 'http*') { if (Test-Path $url) { Copy-Item -Force -Path $url -Destination $dst; Write-ProgressRecord 55 'VERIFYING'; return $true }; return $false }
    try {
        $req = [System.Net.HttpWebRequest]::Create($url)
        $req.Timeout = 120000
        $req.ReadWriteTimeout = 120000
        $req.UserAgent = 'vPod-Windows/1.0'
        $resp = $req.GetResponse()
        try {
            $total = [long]$resp.ContentLength
            if ($total -le 0) { $total = -1 }
            Write-ProgressRecord 5 'DOWNLOADING' 0 $total -1
            $in = $resp.GetResponseStream()
            $out = [System.IO.File]::Create($dst)
            $sw = [System.Diagnostics.Stopwatch]::StartNew()
            $samples = New-Object System.Collections.Generic.List[object]
            [void]$samples.Add(@(0.0, [long]0))
            try {
                $buf = New-Object byte[] 262144
                [long]$done = 0
                $lastEmit = -1.0
                while (($n = $in.Read($buf, 0, $buf.Length)) -gt 0) {
                    $out.Write($buf, 0, $n)
                    $done += $n
                    $now = $sw.Elapsed.TotalSeconds
                    if ($now - $lastEmit -ge 0.1 -or ($total -gt 0 -and $done -eq $total)) {
                        $lastEmit = $now
                        [void]$samples.Add(@($now, $done))
                        $cutoff = $now - 3.0
                        while ($samples.Count -gt 2 -and $samples[1][0] -lt $cutoff) { $samples.RemoveAt(0) }
                        $eta = -1
                        if ($total -gt 0 -and $samples.Count -ge 2) {
                            $dt = [Math]::Max($now - $samples[0][0], 0.000001)
                            $rate = ($done - $samples[0][1]) / $dt
                            if ($rate -gt 0) { $eta = [int][Math]::Max(0, ($total - $done) / $rate) }
                        }
                        if ($total -gt 0) {
                            $pct = [Math]::Min(55, 5 + [int](50 * $done / $total))
                            Write-ProgressRecord $pct 'DOWNLOADING' $done $total $eta
                        } else {
                            Write-ProgressRecord 10 'DOWNLOADING' $done -1 -1
                        }
                    }
                }
            } finally { $out.Dispose(); $in.Dispose() }
            Write-ProgressRecord 55 'VERIFYING'
            return $true
        } finally { $resp.Dispose() }
    } catch { return $false }
}
function Join-Url([string]$base, [string]$url) {
    if (-not $url) { return '' }
    if ($url -like 'http*' -or $url -like 'file://*') { return $url }
    if (-not $base) { return $url }
    if ($base.EndsWith('/')) { return $base + $url }
    return $base.Substring(0, $base.LastIndexOf('/') + 1) + $url
}
function Encode-Path([string]$name) {
    return [System.Uri]::EscapeDataString($name).Replace('+', '%20')
}

function Load-Catalog([bool]$force) {
    Ensure-Dirs
    $cached = @()
    if (Test-Path $CacheFile) {
        if (-not $force) {
            $age = (Get-Date) - (Get-Item $CacheFile).LastWriteTime
            if ($age.TotalSeconds -lt 1800) {
                try { return (Get-Content -Raw -Path $CacheFile | ConvertFrom-Json) } catch { }
            }
        }
        try { $cached = @(Get-Content -Raw -Path $CacheFile | ConvertFrom-Json) } catch { $cached = @() }
    }
    $items = New-Object System.Collections.ArrayList
    $seen = @{}
    $ext = Read-Json $ExtCatalog
    if ($ext -and $ext.extensions) {
        foreach ($e in $ext.extensions) {
            $id = [string]$e.id
            if (-not $id -or ($Excluded -contains $id)) { continue }
            $pick = $null
            foreach ($r in @($e.releases)) {
                if ($r.prerelease) { continue }
                if ([string]$r.firmware_id -ne '660eb6ff') { continue }
                if (-not $r.package -or -not $r.package.url -or -not $r.package.sha256) { continue }
                $pick = $r; break
            }
            if (-not $pick) { continue }
            $needs = @()
            foreach ($n in @($pick.requires)) { if ($n) { $needs += [string]$n } }
            [void]$items.Add([pscustomobject]@{
                kind = 'extension'; id = $id; name = [string]$e.name
                version = [string]$pick.version; author = 'Community'
                description = [string]$e.description
                bytes = [long]$pick.package.size
                url = Join-Url $ExtBase ([string]$pick.package.url)
                sha256 = ([string]$pick.package.sha256).ToLower(); requires = $needs
            })
        }
    }
    $hb = Read-Json $HbCatalog
    if ($hb -and $hb.entries) {
        foreach ($e in $hb.entries) {
            $id = [string]$e.id
            $kind = ([string]$e.kind).ToLower()
            if ($kind -eq 'homebrew-game') { $kind = 'game' }
            if (-not $id -or ($kind -ne 'game' -and $kind -ne 'app')) { continue }
            if (-not $e.package -or -not $e.package.url) { continue }
            $url = [string]$e.package.url
            if ($url -notlike 'https://*' -or $url.Contains('..')) { continue }
            [void]$items.Add([pscustomobject]@{
                kind = $kind; id = $id; name = [string]$e.name
                version = [string]$e.version; author = 'Community'
                description = [string]$e.description
                bytes = [long]$e.package.size; url = $url
                sha256 = ([string]$e.package.sha256).ToLower(); requires = @('homebrew')
            })
        }
    }
    $own = Read-Json $OwnCatalog
    if ($own -and $own.extensions) {
        foreach ($e in $own.extensions) {
            $id = [string]$e.id
            if (-not $id -or ($Excluded -contains $id)) { continue }
            $rel = $null
            foreach ($r in @($e.releases)) { if (-not $r.prerelease -and $r.package -and $r.package.url) { $rel = $r; break } }
            if (-not $rel) { continue }
            $needs = @()
            foreach ($n in @($rel.requires)) { if ($n) { $needs += [string]$n } }
            [void]$items.Add([pscustomobject]@{
                kind = 'extension'; id = $id; name = [string]$e.name
                version = [string]$rel.version; author = 'Ryan Specter'
                description = [string]$e.description
                bytes = [long]$rel.package.size
                url = Join-Url $OwnBase ([string]$rel.package.url)
                sha256 = ([string]$rel.package.sha256).ToLower(); requires = $needs
            })
        }
    }
    $cw = Read-Text $ClickwheelCatalog
    if ($cw) {
        foreach ($line in ($cw -split "`n")) {
            $line = $line.Trim()
            if (-not $line -or $line.StartsWith('#')) { continue }
            $p = $line -split "`t"
            if ($p.Length -lt 9 -or $p[0] -ne 'clickwheel') { continue }
            $id = $p[1].Trim(); $file = $p[4].Trim(); $sha = $p[5].Trim().ToLower()
            if (-not $id -or -not $file -or ($sha -notmatch '^[0-9a-f]{64}$')) { continue }
            $rel = 'games/clickwheel-games/' + (Encode-Path $file)
            [void]$items.Add([pscustomobject]@{
                kind = 'clickwheel'; id = $id; name = $p[2].Trim()
                version = $p[3].Trim(); author = $p[7].Trim()
                description = 'A click-wheel game from the iTunes Store.'
                bytes = [long]$p[6].Trim(); url = $GamesRepo + '/' + $rel
                sha256 = $sha; requires = @('homebrew')
            })
        }
    }
    # A source that could not be reached keeps its previously cached rows, so
    # a refresh while offline never empties the Games list.
    if (-not $ext -or -not $own) {
        foreach ($c in $cached) { if ($c.kind -eq 'extension') { [void]$items.Add($c) } }
    }
    if (-not $hb) {
        foreach ($c in $cached) { if ($c.kind -eq 'game' -or $c.kind -eq 'app') { [void]$items.Add($c) } }
    }
    if (-not $cw) {
        foreach ($c in $cached) { if ($c.kind -eq 'clickwheel') { [void]$items.Add($c) } }
    }
    $merged = New-Object System.Collections.ArrayList
    foreach ($it in $items) {
        $key = $it.kind + ':' + $it.id
        if (-not $seen.ContainsKey($key)) { $seen[$key] = $true; [void]$merged.Add($it) }
    }
    try { ($merged | ConvertTo-Json -Depth 6) | Set-Content -Path $CacheFile -Encoding UTF8 } catch { }
    return $merged
}

function Get-Drive {
    $d = $env:VPOD_DISK
    if (-not $d) { $d = $env:VPOD_FOLDER }
    if (-not $d) { $d = $env:VDISK }
    return $d
}

function Get-StagedMap {
    $m = @{}
    if (Test-Path $StageDir) {
        foreach ($f in (Get-ChildItem -Path $StageDir -Filter '*.json' -ErrorAction SilentlyContinue)) {
            try {
                $j = Get-Content -Raw -Path $f.FullName | ConvertFrom-Json
                if ($j.id -and $j.action) { $m[[string]$j.id] = [string]$j.action }
            } catch { }
        }
    }
    return $m
}

function Read-ManifestVersion([string]$path) {
    try {
        $doc = New-Object System.Xml.XmlDocument
        $doc.XmlResolver = $null
        $doc.Load($path)
        $dict = $null
        foreach ($n in $doc.DocumentElement.ChildNodes) { if ($n.NodeType -eq 'Element' -and $n.Name -eq 'dict') { $dict = $n; break } }
        if (-not $dict) { return '' }
        $v = Get-DictNode $dict 'Version'
        if ($v) { return $v.InnerText.Trim() }
    } catch { }
    return ''
}

function Get-InstalledDetails([string]$drive) {
    $d = @{}
    if (-not $drive -or -not (Test-Path -Path $drive -PathType Container)) { return $d }
    $ext = Join-Path $drive 'Reprise\Extensions'
    if (Test-Path $ext) {
        foreach ($f in (Get-ChildItem -Path $ext -Filter '*.rvx' -ErrorAction SilentlyContinue)) {
            $id = [System.IO.Path]::GetFileNameWithoutExtension($f.Name).ToLower()
            if (-not $d.ContainsKey($id)) { $d[$id] = @{ sha = ''; version = '' } }
            $d[$id].sha = Get-Sha $f.FullName
        }
    }
    foreach ($group in @('Games', 'Apps')) {
        $g = Join-Path $drive ("Reprise\" + $group)
        if (-not (Test-Path $g)) { continue }
        foreach ($dir in (Get-ChildItem -Path $g -Directory -ErrorAction SilentlyContinue)) {
            $id = $dir.Name.ToLower()
            if (-not $d.ContainsKey($id)) { $d[$id] = @{ sha = ''; version = '' } }
            $d[$id].version = Read-ManifestVersion (Join-Path $dir.FullName 'Manifest.plist')
        }
    }
    return $d
}

function Get-State($item, $staged, $details) {
    if ($staged.ContainsKey($item.id)) { return 'staged' }
    $id = $item.id.ToLower()
    if (-not $details.ContainsKey($id)) { return '-' }
    $info = $details[$id]
    if ($item.kind -eq 'extension') {
        if ($item.sha256 -and $info.sha -and ($info.sha -ne $item.sha256)) { return 'update' }
    } elseif ($item.kind -eq 'game' -or $item.kind -eq 'app') {
        if ($item.version -and $info.version -and ($info.version -ne $item.version)) { return 'update' }
    }
    return 'installed'
}

function Cmd-List([string]$kind) {
    $drive = Get-Drive
    $staged = Get-StagedMap
    $details = Get-InstalledDetails $drive
    $want = $kind.ToLower()
    foreach ($it in @(Load-Catalog $false)) {
        if ($want -and $want -ne 'all' -and $it.kind -ne $want) { continue }
        $name = (Get-StoreDisplayName ([string]$it.name)).Replace("`t", ' ')
        $ver = ([string]$it.version).Replace("`t", ' ')
        Write-Out ("{0}`t{1}`t{2}`t{3}`t{4}`t{5}" -f $it.kind, $it.id, $name, $ver, $it.bytes, (Get-State $it $staged $details))
    }
}

function Find-Item($catalog, [string]$id, [string]$kind) {
    foreach ($it in $catalog) {
        if ($it.id -eq $id -and (-not $kind -or $it.kind -eq $kind)) { return $it }
    }
    return $null
}

function Cmd-Stage([string]$kind, [string]$id, [string[]]$seen) {
    Ensure-Dirs
    if (-not $id -or $id.Contains('/') -or $id.Contains('\') -or $id -eq '.' -or $id -eq '..') { Fail "Invalid item id: $id" }
    $catalog = Load-Catalog $false
    $match = Find-Item $catalog $id $kind
    if (-not $match) { Fail "Unknown item: $id" }
    $drive = Get-Drive
    $have = @{}
    foreach ($k in (Get-InstalledDetails $drive).Keys) { $have[$k] = $true }
    foreach ($k in (Get-StagedMap).Keys) { $have[$k.ToLower()] = $true }
    foreach ($need in @($match.requires)) {
        if (-not $need -or $have.ContainsKey($need.ToLower())) { continue }
        if ($seen -contains $need) { continue }
        $dep = Find-Item $catalog $need 'extension'
        if (-not $dep) { continue }
        $next = @($seen) + $id
        Cmd-Stage 'extension' $need $next
        if ($LASTEXITCODE -ne 0) { return }
    }
    $ext = '.rvx'
    if ($match.kind -eq 'game' -or $match.kind -eq 'app') { $ext = '.zip' }
    if ($match.kind -eq 'clickwheel') { $ext = '.zip' }
    $dst = Join-Path $StageDir ($match.id + $ext)
    if (Test-Path $dst) { Remove-Item -Force $dst }
    if (-not (Download-File $match.url $dst)) { Fail "Download failed: $id" }
    if (-not (Test-Path $dst) -or (Get-Item $dst).Length -eq 0) { Fail "Download failed: $id" }
    if ($match.sha256 -and ((Get-Sha $dst) -ne $match.sha256)) {
        Remove-Item -Force $dst
        Fail "$id does not match its catalog checksum"
    }
    $meta = @{ id = $match.id; kind = $match.kind; action = 'install'; payload = $dst; name = [string]$match.name }
    ($meta | ConvertTo-Json) | Set-Content -Path (Join-Path $StageDir ($match.id + '.json')) -Encoding UTF8
    if ($seen.Count -eq 0) { Write-ProgressRecord 75 'STAGED'; Write-Out 'ok' }
}

function Cmd-Remove([string]$kind, [string]$id) {
    Ensure-Dirs
    if (-not $id -or $id.Contains('/') -or $id.Contains('\')) { Fail "Invalid item id: $id" }
    if (-not $kind) { $kind = 'extension' }
    $meta = @{ id = $id; kind = $kind; action = 'remove' }
    ($meta | ConvertTo-Json) | Set-Content -Path (Join-Path $StageDir ($id + '.json')) -Encoding UTF8
    Write-Out 'ok'
}

function Copy-Tree([string]$src, [string]$dst) {
    if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
    New-Item -ItemType Directory -Path $dst -Force | Out-Null
    Copy-Item -Path (Join-Path $src '*') -Destination $dst -Recurse -Force
}

function Get-ZipEntries([string]$path) {
    $zip = [System.IO.Compression.ZipFile]::OpenRead($path)
    $list = New-Object System.Collections.ArrayList
    try {
        foreach ($e in $zip.Entries) { [void]$list.Add($e) }
    } finally { $zip.Dispose() }
    return $list
}

function Test-SafeMember([string]$name) {
    if (-not $name) { return $false }
    $n = $name.Replace('\', '/')
    if ($n.StartsWith('/') -or $n.Contains(':')) { return $false }
    foreach ($part in ($n -split '/')) {
        if ($part -eq '' -or $part -eq '.' -or $part -eq '..') { return $false }
        if ($part.EndsWith(' ') -or $part.EndsWith('.')) { return $false }
        foreach ($ch in $part.ToCharArray()) {
            $c = [int]$ch
            if ($c -lt 32 -or $c -eq 127 -or ':*?"<>|'.Contains([string]$ch)) { return $false }
        }
    }
    return $true
}

function Read-ZipText([string]$path, [string]$member) {
    $zip = [System.IO.Compression.ZipFile]::OpenRead($path)
    try {
        $e = $zip.GetEntry($member)
        if (-not $e) { return $null }
        $sr = New-Object System.IO.StreamReader($e.Open())
        try { return $sr.ReadToEnd() } finally { $sr.Dispose() }
    } finally { $zip.Dispose() }
}

function Read-PlistDict([string]$xml) {
    $doc = New-Object System.Xml.XmlDocument
    $doc.XmlResolver = $null
    $doc.LoadXml($xml)
    foreach ($n in $doc.DocumentElement.ChildNodes) {
        if ($n.NodeType -eq 'Element' -and $n.Name -eq 'dict') { return $n }
    }
    throw "That game's Manifest.plist cannot be read."
}

function Get-DictNode($dict, [string]$key) {
    $kids = @($dict.ChildNodes | Where-Object { $_.NodeType -eq 'Element' })
    for ($i = 0; $i + 1 -lt $kids.Count; $i++) {
        if ($kids[$i].Name -eq 'key' -and $kids[$i].InnerText -eq $key) { return $kids[$i + 1] }
    }
    return $null
}

function Get-DictString($dict, [string]$key) {
    $v = Get-DictNode $dict $key
    if ($v -and $v.Name -eq 'string') { return $v.InnerText.Trim() }
    return ''
}

function Get-ManifestName($dict) {
    foreach ($key in @('Name', 'name', 'CFBundleDisplayName', 'CFBundleName')) {
        $v = Get-DictString $dict $key
        if ($v) { return $v }
    }
    return ''
}

function Get-SafeId([string]$text) {
    $s = [System.Text.RegularExpressions.Regex]::Replace($text, '[^A-Za-z0-9._-]', '_')
    if (-not $s -or $s -eq '.' -or $s -eq '..' -or $s.Length -gt 48) { return '' }
    return $s
}

$EncryptedMsg = 'That game is encrypted. Only unencrypted zip and .ipg bundles can be installed from a file.'

function Inspect-GameFile([string]$path) {
    if (-not (Test-Path -Path $path -PathType Leaf)) { throw "File not found: $path" }
    $size = (Get-Item $path).Length
    if ($size -gt (128MB)) { throw 'That file is larger than 128 MB.' }
    $files = @{}
    $seen = @{}
    $count = 0
    $expanded = [long]0
    $unwrapDir = Join-Path ([System.IO.Path]::GetTempPath()) ('vpod-unwrap-' + [Guid]::NewGuid().ToString('N'))
    $actualPath = Unwrap-NestedZipIfNeeded $path $unwrapDir
    try {
        try { $entries = Get-ZipEntries $actualPath } catch { throw 'That file is not a zip or .ipg game bundle.' }
        foreach ($e in $entries) {
            $raw = $e.FullName.Replace('\', '/')
            if ($raw.EndsWith('/')) { $raw = $raw.TrimEnd('/') }
            if (-not $raw) { continue }
            $count++
            if ($count -gt 4096) { throw 'That file has too many files inside it.' }
            if (-not (Test-SafeMember $raw)) { throw 'That file has an unsafe path inside it.' }
            $expanded += $e.Length
            if ($expanded -gt (256MB)) { throw 'That file unpacks to more than 256 MB.' }
            $low = $raw.ToLower()
            if ($seen.ContainsKey($low)) { throw 'That file holds two files with the same name.' }
            $seen[$low] = $true
            $base = $low
            if ($base.Contains('/')) { $base = $base.Substring($base.LastIndexOf('/') + 1) }
            if ($base.EndsWith('.sinf') -or $base -eq 'manifest.plist.p7b') { throw $EncryptedMsg }
            if (-not $raw.EndsWith('/')) { $files[$raw] = $e.Length }
        }
        # RepriseOS homebrew package shape.
        $roots = @{}
        $packageShape = $true
        foreach ($f in $files.Keys) {
            $parts = $f -split '/'
            if ($parts.Length -lt 3 -or $parts[0] -ne 'Reprise' -or ($parts[1] -ne 'Games' -and $parts[1] -ne 'Apps')) {
                $packageShape = $false; break
            }
            $roots[$parts[1] + '/' + $parts[2]] = $true
        }
        if ($packageShape -and $roots.Count -eq 1) {
            $root = @($roots.Keys)[0]
            $slash = $root.IndexOf('/')
            $group = $root.Substring(0, $slash)
            $id = $root.Substring($slash + 1)
            if ($id -notmatch '^[a-z0-9][a-z0-9_-]{0,31}$') { throw "That package's name is not a valid game id." }
            $manifestRel = "Reprise/$group/$id/Manifest.plist"
            if (-not $files.ContainsKey($manifestRel)) { throw 'That package has no Manifest.plist.' }
            $dict = Read-PlistDict (Read-ZipText $actualPath $manifestRel)
            if ((Get-DictNode $dict 'DRM') -and (Get-DictNode $dict 'DRM').Name -eq 'true') { throw $EncryptedMsg }
            $guid = Get-DictString $dict 'GUID'
            $version = Get-DictString $dict 'Version'
            $listed = Get-DictNode $dict 'Files'
            if ($guid -ne $id -or -not $version -or -not $listed -or $listed.Name -ne 'array') {
                throw 'That package does not match its Manifest.plist.'
            }
            $prefix = "Reprise/$group/$id/"
            $actual = @{}
            foreach ($f in $files.Keys) {
                if ($f -eq $manifestRel) { continue }
                $actual[$f.Substring($prefix.Length).ToLower()] = $files[$f]
            }
            $want = @{}
            foreach ($fe in @($listed.ChildNodes | Where-Object { $_.NodeType -eq 'Element' })) {
                if ($fe.Name -ne 'dict') { throw 'That package does not match its Manifest.plist.' }
                $p = Get-DictString $fe 'Path'
                $sz = Get-DictString $fe 'Size'
                if (-not $p -or -not (Test-SafeMember $p)) { throw 'That package does not match its Manifest.plist.' }
                $n = 0
                [void][long]::TryParse($sz, [ref]$n)
                $want[$p.ToLower()] = $n
            }
            if ($actual.Count -ne $want.Count) { throw 'That package does not match its Manifest.plist.' }
            foreach ($k in $want.Keys) {
                if (-not $actual.ContainsKey($k) -or [long]$actual[$k] -ne [long]$want[$k]) {
                    throw 'That package does not match its Manifest.plist.'
                }
            }
            $kind = 'game'; if ($group -eq 'Apps') { $kind = 'app' }
            $name = Get-ManifestName $dict
            if (-not $name) { $name = $id }
            return @{ kind = $kind; id = $id; name = $name; version = $version }
        }
        # Unencrypted click-wheel bundle: Manifest.plist at the root or in one folder.
        $manifestRel = $null
        foreach ($f in $files.Keys) {
            $base = $f
            if ($base.Contains('/')) { $base = $base.Substring($base.LastIndexOf('/') + 1) }
            if ($base -ieq 'Manifest.plist') {
                if (-not $manifestRel -or $f.Length -lt $manifestRel.Length) { $manifestRel = $f }
            }
        }
        if (-not $manifestRel) { throw 'No Manifest.plist found. That file is not a game bundle.' }
        $bundle = ''
        if ($manifestRel.Contains('/')) { $bundle = $manifestRel.Substring(0, $manifestRel.LastIndexOf('/')) }
        if ($bundle.Contains('/')) { throw 'That file is not a game bundle.' }
        if ($bundle) {
            foreach ($f in $files.Keys) { if (-not $f.StartsWith($bundle + '/')) { throw 'That file is not a game bundle.' } }
        }
        $dict = Read-PlistDict (Read-ZipText $actualPath $manifestRel)
        if ((Get-DictNode $dict 'DRM') -and (Get-DictNode $dict 'DRM').Name -eq 'true') { throw $EncryptedMsg }
        $classic = $null
        $platforms = Get-DictNode $dict 'Platforms'
        if ($platforms -and $platforms.Name -eq 'array') {
            foreach ($p in @($platforms.ChildNodes | Where-Object { $_.NodeType -eq 'Element' })) {
                if ($p.Name -eq 'dict' -and (Get-DictString $p 'PlatformID') -eq '3') { $classic = $p; break }
            }
        } elseif ((Get-DictString $dict 'PlatformID') -eq '3') {
            $classic = $dict
        }
        $exe = ''
        if ($classic) { $exe = Get-DictString $classic 'ExecutablePath' }
        if (-not $exe) { $exe = Get-DictString $dict 'ExecutablePath' }
        if (-not $classic -or -not $exe) { throw 'That game bundle has no iPod classic executable.' }
        $exeRel = $exe
        if ($bundle) { $exeRel = $bundle + '/' + $exe }
        if (-not $files.ContainsKey($exeRel)) { throw 'That game bundle is missing its executable.' }
        $id = Get-SafeId (Get-DictString $dict 'GUID')
        if (-not $id) {
            $stem = [System.IO.Path]::GetFileNameWithoutExtension($path)
            $id = Get-SafeId $stem
            if (-not $id) { $id = 'game' }
        }
        $name = Get-ManifestName $dict
        if (-not $name) { $name = [System.IO.Path]::GetFileName($path) }
        $version = Get-DictString $dict 'Version'
        if (-not $version) { $version = '1.0' }
        return @{ kind = 'clickwheel'; id = $id; name = $name; version = $version }
    } finally {
        if ($actualPath -ne $path -and (Test-Path $unwrapDir)) { Remove-Item -Recurse -Force $unwrapDir -ErrorAction SilentlyContinue }
    }
}

function Cmd-InspectFile([string]$path) {
    try { $info = Inspect-GameFile $path } catch { Fail $_.Exception.Message }
    Write-Out ("ok`t{0}`t{1}`t{2}" -f $info.kind, $info.id, $info.name)
}

function Cmd-InstallFile([string]$path) {
    Ensure-Dirs
    try { $info = Inspect-GameFile $path } catch { Fail $_.Exception.Message }
    $ext = '.zip'
    if ($path.ToLower().EndsWith('.ipg')) { $ext = '.ipg' }
    $payload = Join-Path $StageDir ($info.id + $ext)
    Copy-Item -Force -Path $path -Destination $payload
    $meta = @{ id = $info.id; kind = $info.kind; action = 'install'; payload = $payload; name = $info.name; source = 'file' }
    ($meta | ConvertTo-Json) | Set-Content -Path (Join-Path $StageDir ($info.id + '.json')) -Encoding UTF8
    Write-ProgressRecord 75 'STAGED'
    Write-Out ("ok`t{0}`t{1}`t{2}" -f $info.kind, $info.id, $info.name)
}

function Clean-GameManifest([string]$path) {
    $doc = New-Object System.Xml.XmlDocument
    $doc.XmlResolver = $null
    $doc.Load($path)
    $dict = $null
    foreach ($n in $doc.DocumentElement.ChildNodes) { if ($n.NodeType -eq 'Element' -and $n.Name -eq 'dict') { $dict = $n; break } }
    if (-not $dict) { throw 'Manifest.plist is not a dictionary' }
    Clean-Dict $dict
    $classic = $false
    if ((Get-DictString $dict 'PlatformID') -eq '3') { $classic = $true }
    $platforms = Get-DictNode $dict 'Platforms'
    if (-not $classic -and $platforms -and $platforms.Name -eq 'array') {
        foreach ($p in @($platforms.ChildNodes | Where-Object { $_.NodeType -eq 'Element' })) {
            if ($p.Name -eq 'dict' -and (Get-DictString $p 'PlatformID') -eq '3') { $classic = $true; break }
        }
    }
    if (-not $classic) { throw 'no iPod classic (platform 3) executable' }
    $settings = New-Object System.Xml.XmlWriterSettings
    $settings.Indent = $true
    $settings.Encoding = New-Object System.Text.UTF8Encoding($false)
    $w = [System.Xml.XmlWriter]::Create($path, $settings)
    try { $doc.Save($w) } finally { $w.Dispose() }
}

function Clean-Dict($dict) {
    $kids = @($dict.ChildNodes | Where-Object { $_.NodeType -eq 'Element' })
    for ($i = 0; $i + 1 -lt $kids.Count; $i += 2) {
        $k = $kids[$i]; $v = $kids[$i + 1]
        if ($k.Name -ne 'key') { continue }
        $key = $k.InnerText
        if ($GameManifestKeys -notcontains $key) {
            [void]$dict.RemoveChild($k); [void]$dict.RemoveChild($v); $i -= 2
            continue
        }
        if (($key -eq 'DRM' -or $key -eq 'Verify') -and $v.Name -eq 'true') {
            $f = $dict.OwnerDocument.CreateElement('false')
            [void]$dict.ReplaceChild($f, $v)
        } elseif ($v.Name -eq 'dict') {
            Clean-Dict $v
        } elseif ($v.Name -eq 'array') {
            foreach ($c in @($v.ChildNodes | Where-Object { $_.NodeType -eq 'Element' })) {
                if ($c.Name -eq 'dict') { Clean-Dict $c }
            }
        }
    }
}

function Expand-Safe([string]$zipPath, [string]$dest) {
    if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
    New-Item -ItemType Directory -Path $dest -Force | Out-Null
    $zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        foreach ($e in $zip.Entries) {
            $rel = $e.FullName.Replace('\', '/')
            if ($rel.EndsWith('/')) { continue }
            if (-not (Test-SafeMember $rel)) { throw "That zip has an unsafe path inside it: $rel" }
            $target = Join-Path $dest ($rel.Replace('/', '\'))
            $parent = Split-Path -Parent $target
            if (-not (Test-Path $parent)) { New-Item -ItemType Directory -Path $parent -Force | Out-Null }
            [System.IO.Compression.ZipFileExtensions]::ExtractToFile($e, $target, $true)
        }
    } finally { $zip.Dispose() }
}

function Install-Homebrew([string]$drive, [string]$kind, [string]$id, [string]$payload) {
    $group = 'Games'; if ($kind -eq 'app') { $group = 'Apps' }
    $work = Join-Path $StageDir ('.work-' + $id)
    $unwrapWork = Join-Path $StageDir ('.unwrap-' + $id)
    try {
        $payloadActual = Unwrap-NestedZipIfNeeded $payload $unwrapWork
        Expand-Safe $payloadActual $work
        $base = Join-Path $work ("Reprise\" + $group)
        if (Test-Path $base) {
            foreach ($d in (Get-ChildItem -Path $base -Directory)) {
                Copy-Tree $d.FullName (Join-Path $drive ("Reprise\" + $group + "\" + $d.Name))
            }
        } else {
            throw 'No RepriseOS homebrew game/app folder found in zip'
        }
    } finally {
        if (Test-Path $work) { Remove-Item -Recurse -Force $work }
        if (Test-Path $unwrapWork) { Remove-Item -Recurse -Force $unwrapWork }
    }
}

function Install-Clickwheel([string]$drive, [string]$id, [string]$payload) {
    $work = Join-Path $StageDir ('.work-' + $id)
    $unwrapWork = Join-Path $StageDir ('.unwrap-' + $id)
    try {
        $payloadActual = Unwrap-NestedZipIfNeeded $payload $unwrapWork
        Expand-Safe $payloadActual $work
        $manifests = @(Get-ChildItem -Path $work -Recurse -Filter 'Manifest.plist' -File)
        if ($manifests.Count -eq 0) { throw "$id`: no Manifest.plist in click-wheel game zip" }
        $bundle = $manifests[0].DirectoryName
        if ($bundle -ne $work -and (Split-Path -Parent $bundle) -ne $work) { throw "$id`: unexpected game folder shape" }
        Clean-GameManifest (Join-Path $bundle 'Manifest.plist')
        foreach ($f in @(Get-ChildItem -Path $bundle -Recurse -File)) {
            if ($f.Name.EndsWith('.sinf') -or $f.Name -eq 'Manifest.plist.p7b' -or $f.Name.StartsWith('._') -or $f.Name -eq '.DS_Store') {
                Remove-Item -Force $f.FullName
            }
        }
        Copy-Tree $bundle (Join-Path $drive ("Reprise\Games\" + $id))
    } finally {
        if (Test-Path $work) { Remove-Item -Recurse -Force $work }
        if (Test-Path $unwrapWork) { Remove-Item -Recurse -Force $unwrapWork }
    }
}

function Cmd-Apply([string]$drive) {
    Ensure-Dirs
    if (-not $drive -or -not (Test-Path -Path $drive -PathType Container)) { Fail "Folder drive not found: $drive" }
    $applied = 0
    foreach ($metaFile in (Get-ChildItem -Path $StageDir -Filter '*.json' -ErrorAction SilentlyContinue | Sort-Object Name)) {
        try { $meta = Get-Content -Raw -Path $metaFile.FullName | ConvertFrom-Json } catch { continue }
        $id = [string]$meta.id
        $kind = ([string]$meta.kind).ToLower()
        $action = [string]$meta.action
        if (-not $id -or $id.Contains('/') -or $id.Contains('\') -or $id -eq '.' -or $id -eq '..') {
            Remove-Item -Force $metaFile.FullName; continue
        }
        if ($action -eq 'install') {
            $payload = [string]$meta.payload
            if (-not (Test-Path $payload)) { continue }
            if ($kind -eq 'extension') {
                $extDir = Join-Path $drive 'Reprise\Extensions'
                if (-not (Test-Path $extDir)) { New-Item -ItemType Directory -Path $extDir -Force | Out-Null }
                Copy-Item -Force -Path $payload -Destination (Join-Path $extDir ($id + '.rvx'))
                $removed = Join-Path $drive ("Reprise\Extensions.removed\" + $id + '.rvx')
                if (Test-Path $removed) { Remove-Item -Force $removed }
                Remove-Item -Force $payload
                $applied++
            } elseif ($kind -eq 'clickwheel') {
                Install-Clickwheel $drive $id $payload
                Remove-Item -Force $payload
                $applied++
            } else {
                Install-Homebrew $drive $kind $id $payload
                Remove-Item -Force $payload
                $applied++
            }
        } elseif ($action -eq 'remove') {
            if ($kind -eq 'extension') {
                $src = Join-Path $drive ("Reprise\Extensions\" + $id + '.rvx')
                $removedDir = Join-Path $drive 'Reprise\Extensions.removed'
                if (Test-Path $src) {
                    if (-not (Test-Path $removedDir)) { New-Item -ItemType Directory -Path $removedDir -Force | Out-Null }
                    Move-Item -Force -Path $src -Destination (Join-Path $removedDir ($id + '.rvx'))
                }
            } else {
                $group = 'Games'; if ($kind -eq 'app') { $group = 'Apps' }
                $target = Join-Path $drive ("Reprise\" + $group + "\" + $id)
                if (Test-Path $target) { Remove-Item -Recurse -Force $target }
            }
            $applied++
        }
        Remove-Item -Force $metaFile.FullName
    }
    Write-ProgressRecord 100 'DONE'
    Write-Out ("ok`t" + $applied)
}

function Cmd-Pending {
    if (-not (Test-Path $StageDir)) { return }
    foreach ($f in (Get-ChildItem -Path $StageDir -Filter '*.json' -ErrorAction SilentlyContinue | Sort-Object Name)) {
        try { $m = Get-Content -Raw -Path $f.FullName | ConvertFrom-Json } catch { continue }
        if (-not $m.id) { continue }
        $kind = [string]$m.kind; if (-not $kind) { $kind = 'extension' }
        $action = [string]$m.action; if (-not $action) { $action = 'install' }
        $name = [string]$m.name
        Write-Out ("{0}`t{1}`t{2}`t{3}" -f $m.id, $kind, $action, $name)
    }
}

function Cmd-RefreshCatalog {
    Ensure-Dirs
    [void](Load-Catalog $true)
    Write-Out 'ok'
}

function Cmd-UpdateAll {
    Ensure-Dirs
    $catalog = Load-Catalog $true
    $drive = Get-Drive
    $staged = Get-StagedMap
    $details = Get-InstalledDetails $drive
    $count = 0
    foreach ($it in @($catalog)) {
        if ($it.kind -ne 'extension' -and $it.kind -ne 'game' -and $it.kind -ne 'app') { continue }
        if ((Get-State $it $staged $details) -ne 'update') { continue }
        Cmd-Stage $it.kind $it.id @()
        $count++
    }
    Write-Out ("ok`t" + $count)
}

function Cmd-InstallFirmware([string]$zip) {
    if (-not $zip -or -not (Test-Path -Path $zip -PathType Leaf)) { Fail "File not found: $zip" }
    Ensure-Dirs
    $work = Join-Path $StageDir ('.fw-' + [guid]::NewGuid().ToString('N'))
    try {
        Expand-Safe $zip $work
        $allowed = @('reprise.bin', 'osos.bin', 'rockbox.bin', 'podbox.bin', 'rockpod.bin', 'Firmware-38.9.0.5', 'classic-rsrc.img')
        $found = @()
        foreach ($f in @(Get-ChildItem -Path $work -Recurse -File)) {
            if ($f.Name.EndsWith('.sinf') -or $f.Name -eq 'Manifest.plist.p7b') {
                Fail 'That zip is encrypted; use an unencrypted firmware zip.'
            }
            if ($allowed -contains $f.Name) { $found += $f }
        }
        if ($found.Count -eq 0) { Fail 'No firmware file in that zip (reprise.bin, osos.bin, rockbox.bin, rockpod.bin, podbox.bin).' }
        if (-not (Test-Path $DataDir)) { New-Item -ItemType Directory -Path $DataDir -Force | Out-Null }
        $n = 0
        foreach ($f in $found) {
            Copy-Item -Force -Path $f.FullName -Destination (Join-Path $DataDir $f.Name)
            $n++
        }
        Write-Out ("ok`t" + $n)
    } finally {
        if (Test-Path $work) { Remove-Item -Recurse -Force $work }
    }
}

function Cmd-InstallGames([string]$zip) {
    if (-not $zip -or -not (Test-Path -Path $zip -PathType Leaf)) { Fail "File not found: $zip" }
    $drive = Get-Drive
    if (-not $drive -or -not (Test-Path -Path $drive -PathType Container)) { Fail "Folder drive not found: $drive" }
    Ensure-Dirs
    $work = Join-Path $StageDir ('.games-' + [guid]::NewGuid().ToString('N'))
    $copied = 0
    try {
        Expand-Safe $zip $work
        foreach ($group in @('Games', 'Apps')) {
            $root = Join-Path $work ('Reprise\' + $group)
            if (-not (Test-Path $root)) { continue }
            $dstRoot = Join-Path $drive ('Reprise\' + $group)
            if (-not (Test-Path $dstRoot)) { New-Item -ItemType Directory -Path $dstRoot -Force | Out-Null }
            foreach ($d in @(Get-ChildItem -Path $root -Directory)) {
                Copy-Tree $d.FullName (Join-Path $dstRoot $d.Name)
                $copied++
            }
        }
        if ($copied -eq 0) {
            $info = $null
            try { $info = Inspect-GameFile $zip } catch { Fail $_.Exception.Message }
            if ($info.kind -eq 'clickwheel') {
                Install-Clickwheel $drive $info.id $zip
                $copied = 1
            } else {
                Fail 'That game zip does not contain a RepriseOS homebrew or click-wheel game bundle.'
            }
        }
        Write-Out ("ok`t" + $copied)
    } finally {
        if (Test-Path $work) { Remove-Item -Recurse -Force $work }
    }
}

function Cmd-UpdateReprise([string]$drive) {
    if ($StoreMode) { Fail 'Online updates are off in the Store edition. Use Developer Menu > Install Firmware Zip.' }
    Ensure-Dirs
    if (-not $drive) { $drive = Get-Drive }
    if (-not $drive -or -not (Test-Path -Path $drive -PathType Container)) { Fail 'Folder drive not found for update.' }
    $apiUrl = $env:VPOD_REPRISE_API
    if (-not $apiUrl) { $apiUrl = 'https://api.github.com/repos/RepriseOS/repriseos/releases/latest' }
    $bodyUrl = $env:VPOD_REPRISE_BODY_URL
    if (-not $bodyUrl) { $bodyUrl = 'https://media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main/firmware/guest/classic-2.0.5/reprise.bin' }
    $rel = Read-Json $apiUrl
    if (-not $rel -or -not $rel.tag_name) { Fail 'Could not read the latest RepriseOS release.' }
    $tag = [string]$rel.tag_name
    $assets = @{}
    foreach ($a in @($rel.assets)) { if ($a.name -and $a.browser_download_url) { $assets[[string]$a.name] = [string]$a.browser_download_url } }
    if (-not $assets.ContainsKey('repriseos-classic.zip')) { Fail "$tag has no repriseos-classic.zip" }
    $relDir = Join-Path $CacheDir 'reprise-update'
    if (-not (Test-Path $relDir)) { New-Item -ItemType Directory -Path $relDir -Force | Out-Null }
    $zipPath = Join-Path $relDir 'repriseos-classic.zip'
    if (-not (Download-File $assets['repriseos-classic.zip'] $zipPath)) { Fail 'Download failed: repriseos-classic.zip' }
    $zipSha = Get-Sha $zipPath
    if ($assets.ContainsKey('SHA256SUMS')) {
        $sumsPath = Join-Path $relDir 'SHA256SUMS'
        if (Download-File $assets['SHA256SUMS'] $sumsPath) {
            $expected = ''
            foreach ($line in @(Get-Content -Path $sumsPath)) {
                $parts = ($line.Trim() -split '\s+')
                if ($parts.Length -ge 2 -and $parts[1] -eq 'repriseos-classic.zip') { $expected = $parts[0].ToLower() }
            }
            if ($expected -and $zipSha -ne $expected) { Fail 'repriseos-classic.zip does not match SHA256SUMS.' }
        }
    }
    $work = Join-Path $relDir 'unpacked'
    Expand-Safe $zipPath $work
    $manifestPath = Join-Path $work 'manifest.json'
    if (-not (Test-Path $manifestPath)) { Fail 'RepriseOS bundle has no manifest.json.' }
    $manifest = Get-Content -Raw -Path $manifestPath | ConvertFrom-Json
    $core = 0
    $files = $null
    if ($manifest.components -and $manifest.components.extensions) { $files = $manifest.components.extensions.files }
    if ($files) {
        $extDir = Join-Path $drive 'Reprise\Extensions'
        if (-not (Test-Path $extDir)) { New-Item -ItemType Directory -Path $extDir -Force | Out-Null }
        foreach ($prop in $files.PSObject.Properties) {
            $key = [string]$prop.Name
            $hash = ([string]$prop.Value).ToLower()
            $id = $key.Replace('_', '-')
            if ($id -eq 'battery-percentage') { continue }
            if ($hash -notmatch '^[0-9a-f]{64}$') { Fail "Bad extension digest for $key." }
            $blob = Join-Path $work ($hash + '.blob')
            if (-not (Test-Path $blob)) { Fail "Bundle is missing $hash.blob." }
            if ((Get-Sha $blob) -ne $hash) { Fail "$hash.blob does not match its digest." }
            $removed = Join-Path $drive ('Reprise\Extensions.removed\' + $id + '.rvx')
            if (Test-Path $removed) { continue }
            $dst = Join-Path $extDir ($id + '.rvx')
            if (Test-Path $dst) {
                $bak = Join-Path $drive 'Reprise\Extensions.backup'
                if (-not (Test-Path $bak)) { New-Item -ItemType Directory -Path $bak -Force | Out-Null }
                Copy-Item -Force -Path $dst -Destination (Join-Path $bak ($id + '.rvx'))
            }
            Copy-Item -Force -Path $blob -Destination $dst
            $core++
        }
    }
    $bodyPath = Join-Path $relDir 'reprise.bin'
    if (-not (Download-File $bodyUrl $bodyPath)) { Fail 'Could not download the RepriseOS body.' }
    $head = [System.IO.File]::ReadAllBytes($bodyPath)
    if ($head.Length -lt 4096) { Fail 'Downloaded RepriseOS body is too small.' }
    if ($head.Length -ge 64) {
        $prefix = [System.Text.Encoding]::ASCII.GetString($head, 0, 64)
        if ($prefix.StartsWith('version https://git-lfs.github.com/') -or $prefix.TrimStart().StartsWith('<')) {
            Fail 'Downloaded RepriseOS body is not a firmware body.'
        }
    }
    $fwDir = Join-Path $drive 'Reprise\Firmware'
    if (-not (Test-Path $fwDir)) { New-Item -ItemType Directory -Path $fwDir -Force | Out-Null }
    $fw = Join-Path $fwDir 'reprise.bin'
    if (Test-Path $fw) {
        $bakDir = Join-Path $drive '.vpod\backup'
        if (-not (Test-Path $bakDir)) { New-Item -ItemType Directory -Path $bakDir -Force | Out-Null }
        Copy-Item -Force -Path $fw -Destination (Join-Path $bakDir 'reprise.bin')
    }
    Copy-Item -Force -Path $bodyPath -Destination $fw
    if ($DataDir) {
        if (-not (Test-Path $DataDir)) { New-Item -ItemType Directory -Path $DataDir -Force | Out-Null }
        Copy-Item -Force -Path $bodyPath -Destination (Join-Path $DataDir 'reprise.bin')
    }
    $verDir = Join-Path $drive 'Reprise\Version'
    if (-not (Test-Path $verDir)) { New-Item -ItemType Directory -Path $verDir -Force | Out-Null }
    ($tag + "`n") | Set-Content -Path (Join-Path $verDir 'repriseos') -Encoding ASCII
    $verJson = @{ tag = $tag; version = [string]$manifest.version; bundle_sha256 = $zipSha; core_extensions = $core; body_updated = $true }
    ($verJson | ConvertTo-Json) | Set-Content -Path (Join-Path $drive 'Reprise\REPRISE-VERSION') -Encoding UTF8
    Cmd-UpdateAll
    Cmd-Apply $drive
    Write-Out ("ok`treprise`t" + $tag + "`t" + $core + " core extensions; body updated")
}

switch ($Verb) {
    '--list' {
        if ($StoreMode) { Fail 'Online catalog downloads are off in the Store edition. Use Developer Menu or vPod Play > Add More to import a game zip.' }
        if (-not $A1) { $A1 = 'all' }
        Cmd-List $A1
    }
    '--stage' {
        if ($StoreMode) { Fail 'Online catalog downloads are off in the Store edition.' }
        if (-not $A2) { Fail 'Usage: --stage KIND ID' }
        Cmd-Stage $A1 $A2 @()
    }
    '--remove' { if (-not $A2) { Fail 'Usage: --remove KIND ID' }; Cmd-Remove $A1 $A2 }
    '--apply' { if (-not $A1) { Fail 'Usage: --apply DIR' }; Cmd-Apply $A1 }
    '--pending' { Cmd-Pending }
    '--inspect-file' { if (-not $A1) { Fail 'Usage: --inspect-file PATH' }; Cmd-InspectFile $A1 }
    '--install-file' { if (-not $A1) { Fail 'Usage: --install-file PATH' }; Cmd-InstallFile $A1 }
    '--install-firmware' { if (-not $A1) { Fail 'Usage: --install-firmware PATH' }; Cmd-InstallFirmware $A1 }
    '--install-games' { if (-not $A1) { Fail 'Usage: --install-games PATH' }; Cmd-InstallGames $A1 }
    '--update-all' { if ($StoreMode) { Fail 'Online updates are off in the Store edition.' }; Cmd-UpdateAll }
    '--refresh-catalog' { if ($StoreMode) { Fail 'Online catalog downloads are off in the Store edition.' }; Cmd-RefreshCatalog }
    '--update-reprise' { if ($StoreMode) { Fail 'Online updates are off in the Store edition.' }; Cmd-UpdateReprise $A1 }
    'update' { if ($StoreMode) { Fail 'Online updates are off in the Store edition.' }; Cmd-UpdateAll }
    default { Fail "Unsupported install verb: $Verb" }
}
