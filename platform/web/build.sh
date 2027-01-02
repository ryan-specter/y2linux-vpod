#!/bin/sh
# Build the vPod browser target: copies the static iPod shell to build/ and
# compiles the Classic runner to WebAssembly with Emscripten.
#
#   sh platform/web/build.sh            (uses Docker emscripten/emsdk:latest)
#   EMCC=emcc sh platform/web/build.sh  (uses a local Emscripten SDK)
#
# Environment:
#   VPOD_WEB_OUT   output directory (default: platform/web/build)
#   EMCC_IMAGE     Docker image (default: emscripten/emsdk:latest)
#
# The bundle is self-contained: firmware bodies, the catalogue, game
# packages, the extensions and a demo store all ship inside build/, so a
# static host (GitHub Pages, Cloudflare Pages) serves everything with
# relative paths and no server dependency.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
runner="$root/firmware/runner"
out="${VPOD_WEB_OUT:-$here/build}"
rm -rf "$out"          # the bundle is regenerated whole: no stale bodies or rvx
mkdir -p "$out/games" "$out/assets/firmware" "$out/assets/extensions"

# Source list matches platform/macos/build.sh (Classic runner, host build).
sources="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c s5l8702.c alac.c uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c"

common_flags='-O2 -std=gnu99 -D_FILE_OFFSET_BITS=64 -D"__builtin___clear_cache(a,b)=((void)0)" -I.'
# 768 MB linear memory: guest DRAM/IRAM plus the runner and the pv page
# (guest 0x21000000) all live in one wasm32 memory; no growth so guest
# pointers stay fixed.
link_flags='-sINITIAL_MEMORY=805306368 -sALLOW_MEMORY_GROWTH=0 -sMODULARIZE=1 -sEXPORT_NAME=createVpodRunner -sENVIRONMENT=worker -sINVOKE_RUN=0 -sFORCE_FILESYSTEM=1 -lworkerfs.js -sEXPORTED_FUNCTIONS=_main,_malloc,_free,_putenv,_getenv -sEXPORTED_RUNTIME_METHODS=FS,WORKERFS,callMain,FS_createDataFile,ccall,cwrap,UTF8ToString,stringToUTF8,lengthBytesUTF8,HEAPU32'

echo "vpod-web: compiling the Classic runner to WebAssembly"
if [ -n "${EMCC:-}" ]; then
    (cd "$runner" && $EMCC $common_flags $sources $link_flags -o "$out/vpod-runner.js")
else
    docker run --rm -v "$root":/src -w /src/firmware/runner "${EMCC_IMAGE:-emscripten/emsdk:latest}" \
        sh -c "emcc $sources $common_flags $link_flags -o /src/${out#"$root"/}/vpod-runner.js"
fi

# WORKERFS nodes answer stat with undefined ino/size; BigInt(undefined)
# throws right at "vdisk: scanning /media/drive". Coerce the missing
# fields to zero after the link.
python3 - "$out/vpod-runner.js" <<'PY'
import re, sys
p = sys.argv[1]
s = open(p).read()
s2 = re.sub(r"BigInt\(stat\.([a-z_]+)\)", r"BigInt(stat.\1 || 0)", s)
if s2 != s:
    open(p, "w").write(s2)
    print(f"vpod-web: stat shim hardened for WORKERFS nodes ({s2.count('BigInt(stat')} sites)")
PY

for asset in index.html styles.css app.js worker.js audio-worklet.js; do
    cp "$here/$asset" "$out/$asset"
done

# The firmware bodies ship with the bundle: the firmware picker offers
# every Classic body the repo stages (RepriseOS, Apple stock, Rockbox and
# its two forks). ~26 MB total.
for body in reprise.bin osos.bin rockbox.bin podbox.bin rockpod.bin; do
    src="$root/platform/macos/.build/staged-firmware/$body"
    [ -f "$src" ] || src="$root/firmware/guest/classic-2.0.5/$body"
    [ -f "$src" ] && cp "$src" "$out/assets/firmware/$body" || true
done

# Extensions for the Play contract: the launcher + USB-debug companion.
for rvx in "$root/firmware/guest/classic-2.0.5/extensions/"*.rvx; do
    [ -f "$rvx" ] && cp "$rvx" "$out/assets/extensions/"
done
for ext in play-launcher play-usb-debug; do
    rvx="$root/repriseOS-extensions/extensions/$ext/build/$ext.rvx"
    [ -f "$rvx" ] || rvx="$root/firmware/guest/classic-2.0.5/extensions/$ext.rvx"
    [ -f "$rvx" ] && cp "$rvx" "$out/assets/extensions/$ext.rvx" ||
        echo "vpod-web: WARNING: $ext missing (guest Play launch will miss it)" >&2
done

# The game shelf's catalogue: RepriseOS homebrew packages copied as they
# are, plus the merged catalogue (Apple click-wheel entries carry the names
# Apple never wrote into their manifests; icons come from games/icons/ when
# the catalog lane lands them).
python3 - "$root" "$out" <<'PY'
import json, os, shutil, sys
root, out = sys.argv[1], sys.argv[2]
games = []
packages = []
for dir_name, source in (("clickwheel-games", "Apple click-wheel game"), ("reprise", "RepriseOS homebrew")):
    tsv = os.path.join(root, "games", dir_name, "catalog.tsv")
    if not os.path.exists(tsv):
        continue
    for line in open(tsv, encoding="utf-8"):
        if line.startswith("#"):
            continue
        parts = line.rstrip("\n").split("\t")
        if len(parts) < 7:
            continue
        kind, gid, name, version, package, sha, size = parts[:7]
        games.append({"id": gid, "name": name, "version": version,
                      "source": source, "size": int(size)})
        if source == "RepriseOS homebrew":
            src = os.path.join(root, "games", dir_name, package)
            if os.path.exists(src):
                shutil.copyfile(src, os.path.join(out, "games", package))
                packages.append({"id": gid, "name": name, "url": "games/" + package,
                                 "size": int(size)})
with open(os.path.join(out, "games", "catalog.json"), "w") as f:
    json.dump({"games": games, "packages": packages}, f)
print(f"vpod-web: catalogue {len(games)} games, {len(packages)} downloadable packages")
PY

# The demo store: a synthetic skeleton only — an empty iPod_Control tree
# plus the Reprise extensions — streamed into the browser's own storage on
# first use. No bytes of any host library enter the bundle: the guest boots
# with an empty library and the user fills the drive by dragging files in.
mkdir -p "$out/demo-store/iPod_Control/iTunes" "$out/demo-store/iPod_Control/Music" "$out/demo-store/Reprise/Extensions"
cp "$root/firmware/guest/classic-2.0.5/extensions/"*.rvx "$out/demo-store/Reprise/Extensions/" 2>/dev/null || true
# The identity + firmware files the guest expects on a real drive: the
# harness drive that booted cleanly at 20:56Z carried exactly these two
# beyond the extensions — without Preferences the guest's drive-identity
# scan faults ~20 s in (unmapped read 0xea00002a, software reset).
mkdir -p "$out/demo-store/iPod_Control/Device" "$out/demo-store/Reprise/Firmware"
cp "$root/firmware/poc/Preferences.seed" "$out/demo-store/iPod_Control/Device/Preferences"
cp "$root/firmware/guest/classic-2.0.5/reprise.bin" "$out/demo-store/Reprise/Firmware/reprise.bin"
python3 - "$out/demo-store" <<'PY'
import json, os, sys
root = sys.argv[1]
files = []
for base, _, names in os.walk(root):
    for name in names:
        full = os.path.join(base, name)
        rel = os.path.relpath(full, root)
        files.append({"path": rel, "size": os.path.getsize(full)})
files.sort(key=lambda f: f["path"])
with open(os.path.join(root, "manifest.json"), "w") as f:
    json.dump({"files": files}, f)
print(f"vpod-web: demo store {len(files)} files")
PY
echo "vpod-web: built $out (serve with: node platform/web/serve-demo.mjs)"
