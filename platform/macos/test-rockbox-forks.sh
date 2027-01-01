#!/bin/sh
# test-rockbox-forks.sh: Rockbox fork folders on a folder drive and on
# synthetic iPod-like drives. Covers establish-on-demand (.rockbox beside a
# fork folder), per-fork backups in vPod's data folder, rename swap when the
# visible .rockbox belongs to another fork, fork fingerprinting (PodBox,
# RockPod, stock, generic fallback), a real iPod Classic used as the location
# (adopt + boot the iPod's own setup, never write to the iPod), a real iPod
# volume root (read-only boot), and the fork-switch warning rule.
# Synthetic zips and drives only: no real iPod, no network, no player.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d /tmp/vpod-rockbox-forks.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
same() { [ "$(cat "$1" 2>/dev/null)" = "$2" ] || fail "$1 is not '$2'"; }
jget() {
    python3 -c 'import json,sys
v=json.load(sys.stdin)
for k in sys.argv[1].split("."):
    v = v.get(k) if isinstance(v, dict) else None
print("" if v is None else v)' "$1"
}
snap() {
    python3 - "$1" <<'PY'
import hashlib, os, sys
root = sys.argv[1]
for dp, dn, fn in os.walk(root):
    dn.sort()
    rel = os.path.relpath(dp, root)
    if rel == ".vpod-store" or rel.startswith(".vpod-store/"):
        continue
    for f in sorted(fn):
        p = os.path.join(dp, f)
        print(os.path.relpath(p, root), os.path.getsize(p),
              hashlib.sha256(open(p, "rb").read()).hexdigest())
PY
}

# A fake workspace root whose parent has no vpod-linux checkout, so the cached
# zips are only the synthetic ones below (hermetic: no network, no real zips).
mkdir -p "$tmp/ctl" "$tmp/root" "$tmp/data/fw-cache"
ln -s "$root/firmware" "$tmp/root/firmware"
ln -s "$root/tools" "$tmp/root/tools"
cp "$here/vpod-drive-ctl" "$here/excluded-extensions.txt" "$tmp/ctl/"
python3 - "$tmp/data/fw-cache" <<'PY'
import sys, zipfile
from pathlib import Path
c = Path(sys.argv[1])
def mk(name, files):
    with zipfile.ZipFile(c / name, "w") as z:
        for k, v in files.items():
            z.writestr(".rockbox/" + k, v)
mk("rockbox-ipod6g-4.0.zip", {
    "rockbox.ipod": b"stock-binary-4.0",
    "rockbox-info.txt": b"Target: ipod6g\nVersion: 4.0\nBinary: rockbox.ipod\n",
    "themes/cabbiev2.cfg": b"theme", "codecs/a.codec": b"codec"})
mk("podbox-rockbox-ipod6g.zip", {
    "rockbox.ipod": b"podbox-binary",
    "rockbox-info.txt": b"Target: ipod6g\nVersion: -261219\nBinary: rockbox.ipod\n",
    "default-config.cfg": b"theme: scrim\n", "themes/scrim.cfg": b"scrim",
    "codecs/p.codec": b"codec"})
mk("rockpod-rockbox-ipod6g.zip", {
    "rockbox.ipod": b"rockpod-binary",
    "rockbox-info.txt": b"Target: ipod6g\nVersion: 0a3446e729-260801\nBinary: rockbox.ipod\n",
    "themes/Themify_2.cfg": b"themify", "rocks/h264_poc.rock": b"rock",
    "codecs/r.codec": b"codec"})
PY

export VPOD_ROOT="$tmp/root" VPOD_DATA_DIR="$tmp/data" VPOD_DRIVE_MODE=folder
ctl() { python3 "$tmp/ctl/vpod-drive-ctl" "$@" 2>"$tmp/err" || fail "$*: $(cat "$tmp/err")"; }

echo "1. Empty drive: choosing PodBox establishes both .rockbox and .rockbox-podbox..."
d="$tmp/drive"; mkdir -p "$d"; export VPOD_DISK="$d"
out=$(ctl prepare-guest podbox "$d")
[ "$(printf '%s' "$out" | jget system)" = podbox ] || fail "podbox not prepared: $out"
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = .rockbox-podbox ] || fail "no ROCKBOX_ROOT: $out"
[ -f "$d/.rockbox/rockbox.ipod" ] || fail "stock .rockbox not established beside the fork folder"
[ -f "$d/.rockbox-podbox/rockbox.ipod" ] || fail "PodBox folder missing"
same "$d/.rockbox-podbox/rockbox.ipod" podbox-binary
same "$d/.rockbox/rockbox.ipod" stock-binary-4.0
same "$tmp/data/rockbox/podbox/.rockbox/rockbox.ipod" podbox-binary
[ -f "$tmp/data/rockbox/podbox/backup.json" ] || fail "no PodBox backup metadata"
same "$tmp/data/rockbox/rockbox/.rockbox/rockbox.ipod" stock-binary-4.0
[ "$(ctl rockbox-status "$d" | jget real_ipod)" = False ] || fail "vPod drive flagged as iPod"

echo "2. Fork switch keeps settings and backs up the outgoing folder..."
echo "podbox-setting=1" > "$d/.rockbox-podbox/config.cfg"
echo "stock-setting=1" > "$d/.rockbox/config.cfg"
out=$(ctl prepare-guest rockbox "$d")
[ "$(printf '%s' "$out" | jget system)" = rockbox ] || fail "rockbox not prepared"
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = "" ] || fail "stock should not map a fork root"
same "$tmp/data/rockbox/podbox/.rockbox/config.cfg" "podbox-setting=1"
same "$tmp/data/rockbox/rockbox/.rockbox/config.cfg" "stock-setting=1"
out=$(ctl prepare-guest podbox "$d")
same "$d/.rockbox-podbox/config.cfg" "podbox-setting=1"
same "$d/.rockbox/config.cfg" "stock-setting=1"

echo "3. Missing fork folder restores from its backup (store build, no download)..."
rm -rf "$d/.rockbox-podbox"
out=$(VPOD_STORE_BUILD=1 python3 "$tmp/ctl/vpod-drive-ctl" prepare-guest podbox "$d" 2>"$tmp/err") || fail "restore in store build: $(cat "$tmp/err")"
[ "$(printf '%s' "$out" | jget restored)" = podbox ] || fail "not restored from backup: $out"
same "$d/.rockbox-podbox/config.cfg" "podbox-setting=1"
same "$d/.rockbox-podbox/rockbox.ipod" podbox-binary

echo "4. Visible .rockbox is PodBox (a copied drive): rename swap keeps its settings..."
d2="$tmp/drive2"; mkdir -p "$d2/.rockbox/themes"
printf 'podbox-binary' > "$d2/.rockbox/rockbox.ipod"
printf 'theme: scrim\n' > "$d2/.rockbox/default-config.cfg"
printf 'scrim' > "$d2/.rockbox/themes/scrim.cfg"
printf 'my-podbox-setting=7\n' > "$d2/.rockbox/config.cfg"
export VPOD_DISK="$d2"
out=$(ctl prepare-guest podbox "$d2")
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = .rockbox-podbox ] || fail "no mapping after relocation: $out"
same "$d2/.rockbox-podbox/config.cfg" "my-podbox-setting=7"
same "$d2/.rockbox-podbox/rockbox.ipod" podbox-binary
same "$d2/.rockbox/rockbox.ipod" stock-binary-4.0
[ "$(ctl rockbox-status "$d2" | jget fork)" = rockbox ] || fail "status should report the stock .rockbox now"
# The other direction: stock chosen while .rockbox is PodBox.
d3="$tmp/drive3"; mkdir -p "$d3/.rockbox/themes"
printf 'podbox-binary' > "$d3/.rockbox/rockbox.ipod"
printf 'theme: scrim\n' > "$d3/.rockbox/default-config.cfg"
printf 'scrim' > "$d3/.rockbox/themes/scrim.cfg"
printf 'keepme=1\n' > "$d3/.rockbox/config.cfg"
export VPOD_DISK="$d3"
out=$(ctl prepare-guest rockbox "$d3")
same "$d3/.rockbox-podbox/config.cfg" "keepme=1"
same "$d3/.rockbox/rockbox.ipod" stock-binary-4.0
[ "$(ctl rockbox-status "$d3" | jget fork)" = rockbox ] || fail "stock boot should use the stock .rockbox"

echo "5. Fingerprints: PodBox, RockPod, stock and generic fallback..."
d4="$tmp/drive4"; mkdir -p "$d4"; export VPOD_DISK="$d4"
out=$(ctl prepare-guest rockpod "$d4")
[ "$(printf '%s' "$out" | jget system)" = rockpod ] || fail "rockpod not prepared: $out"
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = .rockbox-rockpod ] || fail "no ROCKBOX_ROOT for RockPod"
[ -f "$d4/.rockbox/rockbox.ipod" ] || fail "stock .rockbox missing beside RockPod"
[ "$(ctl rockbox-status "$d4" | jget fork)" = rockbox ] || fail "visible stock folder not detected as rockbox"
python3 - "$tmp" <<'PY'
import json, subprocess, sys, zipfile
from pathlib import Path
t = Path(sys.argv[1])
with zipfile.ZipFile(t / "custom.zip", "w") as z:
    z.writestr(".rockbox/rockbox.ipod", b"custom-binary")
    z.writestr(".rockbox/rockbox-info.txt", b"Target: ipod6g\nVersion: 9.9-custom\n")
    z.writestr(".rockbox/themes/mine.cfg", b"t")
PY
ctl install-zip "$tmp/custom.zip" "$d4" >/dev/null
[ "$(ctl rockbox-status "$d4" | jget fork)" = rockbox ] || fail "generic fork must fall back to rockbox"
[ "$(ctl rockbox-status "$d4" | jget present)" = True ] || fail "generic fork not present"
same "$d4/.rockbox/rockbox.ipod" custom-binary

echo "6. Synthetic iPod Classic as the chosen location (store drive)..."
ipod="$tmp/ipodvol"
mkdir -p "$ipod/iPod_Control/Device" "$ipod/iPod_Control/iTunes" "$ipod/iPod_Control/Music" \
         "$ipod/.rockbox/themes"
printf 'FirewireGuid: 0x000A2700137F2820\nModelFamily: iPod Classic\n' > "$ipod/iPod_Control/Device/SysInfo"
printf 'mhbd\0\0\0\0' > "$ipod/iPod_Control/iTunes/iTunesDB"
printf 'ipod-podbox-binary' > "$ipod/.rockbox/rockbox.ipod"
printf 'theme: scrim\n' > "$ipod/.rockbox/default-config.cfg"
printf 'scrim' > "$ipod/.rockbox/themes/scrim.cfg"
printf 'ipod-podbox-setting=9\n' > "$ipod/.rockbox/config.cfg"
export VPOD_DRIVE_LOCATION="$ipod" VPOD_DISK="$ipod/.vpod-store/drive"
ctl init "$ipod/.vpod-store/drive" >/dev/null
before=$(snap "$ipod")
out=$(ctl prepare-guest rockbox "$ipod/.vpod-store/drive")
[ "$(printf '%s' "$out" | jget real_ipod)" = True ] || fail "iPod location not detected: $out"
[ "$(printf '%s' "$out" | jget system)" = podbox ] || fail "detected fork did not drive the boot: $out"
[ "$(printf '%s' "$out" | jget detected_fork)" = podbox ] || fail "PodBox not detected on the iPod: $out"
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = .rockbox-podbox ] || fail "PodBox not mapped: $out"
same "$ipod/.vpod-store/drive/.rockbox-podbox/config.cfg" "ipod-podbox-setting=9"
same "$ipod/.vpod-store/drive/.rockbox-podbox/rockbox.ipod" "ipod-podbox-binary"
same "$tmp/data/fw/podbox/rockbox.ipod" "ipod-podbox-binary"
same "$tmp/data/rockbox/podbox/.rockbox/config.cfg" "ipod-podbox-setting=9"
[ "$before" = "$(snap "$ipod")" ] || fail "the iPod's own files changed"
out=$(ctl prepare-guest podbox "$ipod/.vpod-store/drive")
[ "$(printf '%s' "$out" | jget system)" = podbox ] || fail "explicit PodBox on the iPod: $out"
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = .rockbox-podbox ] || fail "explicit PodBox not mapped"
out=$(ctl prepare-guest rockpod "$ipod/.vpod-store/drive")
[ "$(printf '%s' "$out" | jget system)" = rockpod ] || fail "explicit RockPod on the iPod: $out"
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = .rockbox-rockpod ] || fail "RockPod not mapped"
[ "$before" = "$(snap "$ipod")" ] || fail "changing fork wrote to the iPod"
[ "$(ctl rockbox-status "$ipod/.vpod-store/drive" | jget real_ipod)" = True ] || fail "status missed the iPod"
[ "$(ctl rockbox-status "$ipod/.vpod-store/drive" | jget fork)" = podbox ] || fail "status missed PodBox on the iPod"

echo "7. Synthetic iPod Classic as the drive root: read-only boot of its own setup..."
ipodroot="$tmp/ipodroot"
cp -R "$ipod" "$ipodroot"; rm -rf "$ipodroot/.vpod-store"
export VPOD_DISK="$ipodroot"; unset VPOD_DRIVE_LOCATION
before=$(snap "$ipodroot")
out=$(ctl prepare-guest rockbox "$ipodroot")
[ "$(printf '%s' "$out" | jget real_ipod)" = True ] || fail "iPod drive root not detected: $out"
[ "$(printf '%s' "$out" | jget drive_kind)" = ipod-volume ] || fail "wrong drive kind: $out"
[ "$(printf '%s' "$out" | jget system)" = podbox ] || fail "iPod's PodBox not booted: $out"
[ "$(printf '%s' "$out" | jget env.VDISK_READONLY)" = 1 ] || fail "iPod drive root not read-only: $out"
[ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = "" ] || fail "iPod root should boot .rockbox directly"
[ "$(printf '%s' "$out" | jget body)" = "$ipodroot/.rockbox/rockbox.ipod" ] || fail "body is not the iPod's rockbox.ipod"
[ "$before" = "$(snap "$ipodroot")" ] || fail "iPod drive root was written to"
[ ! -e "$ipodroot/.vpod-folder-drive" ] || fail "vPod marker written to the iPod"
out=$(ctl prepare-guest reprise "$ipodroot")
[ ! -e "$ipodroot/.vpod-folder-drive" ] || fail "reprise prepare wrote a vPod marker to the iPod"
[ "$before" = "$(snap "$ipodroot")" ] || fail "reprise prepare wrote to the iPod"
[ "$(ctl rockbox-status "$ipodroot" | jget fork)" = podbox ] || fail "status missed PodBox on the iPod root"

echo "8. iPod with no Rockbox: clear refusal, no writes..."
norb="$tmp/ipod-norb"
mkdir -p "$norb/iPod_Control/Device"
printf 'FirewireGuid: 0x000A2700137F2820\n' > "$norb/iPod_Control/Device/SysInfo"
export VPOD_DISK="$norb"
before=$(snap "$norb")
if out=$(python3 "$tmp/ctl/vpod-drive-ctl" prepare-guest rockbox "$norb" 2>"$tmp/err"); then
    fail "a Rockbox build was prepared on an iPod with no Rockbox"
fi
printf '%s' "$out" | grep -q 'never writes to the iPod' || fail "refusal did not explain itself: $out"
[ "$before" = "$(snap "$norb")" ] || fail "the iPod was written to"
[ ! -e "$norb/.vpod-folder-drive" ] || fail "vPod marker written to the iPod"

echo "9. Fork-switch warning rule (Swift helper)..."
mkdir -p "$tmp/swift"
cp "$here/test-rockbox-forks.swift" "$tmp/swift/main.swift"
swiftc -O -suppress-warnings -swift-version 5 -target arm64-apple-macos13.0 \
    "$here/Sources/VpodMac/RockboxForkGuard.swift" "$tmp/swift/main.swift" \
    -o "$tmp/swift/test-rockbox-forks"
"$tmp/swift/test-rockbox-forks"

echo "10. Runner boot of a fork on a folder drive (real zips + built runner, when present)..."
real_zips="$root/../vpod-linux/firmware/.cache/ci-inputs"
runner="$here/.build/runner-host"
if [ -f "$real_zips/podbox-rockbox-ipod6g.zip" ] && [ -f "$real_zips/rockbox-ipod6g-4.0.zip" ] \
        && [ -x "$runner" ]; then
    export VPOD_ROOT="$root" VPOD_DATA_DIR="$tmp/run-data"
    mkdir -p "$tmp/run-data/fw-cache" "$tmp/rundrive" "$tmp/run"
    cp "$real_zips/podbox-rockbox-ipod6g.zip" "$real_zips/rockbox-ipod6g-4.0.zip" "$tmp/run-data/fw-cache/"
    out=$(ctl prepare-guest podbox "$tmp/rundrive")
    [ "$(printf '%s' "$out" | jget env.ROCKBOX_ROOT)" = .rockbox-podbox ] || fail "PodBox not prepared on the runner drive"
    python3 - "$runner" "$tmp/rundrive" "$tmp/run-data/fw/podbox/rockbox.ipod" "$tmp/run" "$root" <<'PY'
import os, signal, subprocess, sys, time
runner, drive, body, run, root = sys.argv[1:6]
os.mkfifo(run + "/frames.fifo")
env = dict(os.environ)
env.update({"RUNNER_TMP": run + "/", "FRAMES_FIFO": run + "/frames.fifo", "AUDIO_OUT": "-",
            "HIBERNATE_ON_EOF": "1", "CLICKER": "0", "VPOD_MACHINE": "classic",
            "VPOD_ROOT": root, "VPOD_DATA_DIR": os.path.dirname(os.path.dirname(os.path.dirname(body))),
            "VPOD_DISK": drive, "VDISK": drive, "VDISK_SECTOR_SIZE": "4096",
            "PODIUM_MEDIA": drive, "ROCKBOX_ROOT": ".rockbox-podbox", "VPOD_USB_VBUS": "0"})
log = open(run + "/runner.log", "wb")
p = subprocess.Popen([runner, body, drive], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                     stderr=log, env=env, cwd=root)
time.sleep(4)
if p.poll() is None:
    p.send_signal(signal.SIGTERM)
    try: p.wait(timeout=4)
    except Exception: p.kill()
text = open(run + "/runner.log", "rb").read().decode("utf-8", "replace")
if p.returncode == 78:
    sys.exit("FAIL: runner refused the fork folder (exit 78)")
if "rockbox root: .rockbox-podbox is this build's .rockbox" not in text:
    sys.exit("FAIL: runner did not map .rockbox-podbox to /.rockbox:\n" + text[:600])
if "loaded Rockbox ipod6g" not in text:
    sys.exit("FAIL: runner did not load the PodBox binary:\n" + text[:600])
PY
    echo "   runner mapped .rockbox-podbox to /.rockbox and loaded PodBox"
else
    echo "   skipped (real zips or built runner not present on this host)"
fi

echo "test-rockbox-forks: PASS"
