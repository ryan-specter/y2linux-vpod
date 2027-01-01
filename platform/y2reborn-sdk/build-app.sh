#!/bin/sh
# build-app.sh: build the vPod and vPod Play Y2Linux / Y2Reborn app packages
# (app SDK interface 2, manifest schema 1) from this tree.
#
#   sh platform/y2reborn-sdk/build-app.sh
#
# Produces:
#   platform/y2reborn-sdk/build/runner/vpod-runner        armv7 hard-float engine
#   platform/y2reborn-sdk/play-launcher/build/play-launcher.rvx   RepriseOS extension
#   platform/y2reborn-sdk/vpod/build/vpod/                full vPod app folder
#   platform/y2reborn-sdk/vpod-play/build/vpod-play/      vPod Play app folder
#   platform/y2reborn-sdk/dist/vPod-Reborn-app-0.10.0-preview.20270101.zip
#
# Needs: docker (images vpod-arm:latest with python3 + arm-linux-gnueabihf-gcc,
# and vpod-arm:soft with arm-linux-gnueabi-gcc), or Y2_CC / Y2_DOCKER_IMAGE
# overrides; python3 on the host; git clone of Y2Linux with origin/main at
# Beta 10.4+ (Y2LINUX_REPO, default ~/Documents/GitHub/y2linux) for sdk/;
# an rvx-sdk 2.21 checkout (RVX_SDK, default ~/Documents/GitHub/repriseos-v0.5.5/rvx-sdk).
set -eu

here=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
out="$here/build"
dist="$here/dist"
runner_image=${Y2_DOCKER_IMAGE:-vpod-arm:latest}
soft_image=${RVX_DOCKER_IMAGE:-vpod-arm:soft}
y2linux_repo=${Y2LINUX_REPO:-$HOME/Documents/GitHub/y2linux}
rvx_sdk=${RVX_SDK:-$HOME/Documents/GitHub/repriseos-v0.5.5/rvx-sdk}

mkdir -p "$out/runner" "$out/sdk" "$dist"

echo "== 1/6 vPod engine (armv7 hard-float)"
runner_src="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c vpu.c"
if [ -n "${Y2_CC:-}" ] && command -v "$Y2_CC" >/dev/null 2>&1; then
    (cd "$root/firmware/runner" && $Y2_CC -O2 -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. $runner_src faad/*.o -lpthread -lm -o "$out/runner/vpod-runner")
else
    docker run --rm -v "$root:/src" -w /src/firmware/runner "$runner_image" sh -c \
        "arm-linux-gnueabihf-gcc -O2 -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. $runner_src faad/*.o -lpthread -lm -o /src/platform/y2reborn-sdk/build/runner/vpod-runner"
fi
ls -la "$out/runner/vpod-runner"

echo "== 2/6 Play Launcher RepriseOS extension (rvx SDK 2.21)"
mkdir -p "$here/play-launcher/build"
if [ -f "$rvx_sdk/rv.mk" ]; then
    rm -rf "$out/rvx"
    mkdir -p "$out/rvx/play-launcher"
    cp -R "$rvx_sdk" "$out/rvx/sdk"
    rm -rf "$out/rvx/sdk/__pycache__"
    cp -R "$here/play-launcher/." "$out/rvx/play-launcher/"
    rm -rf "$out/rvx/play-launcher/build"
    docker run --rm -v "$out/rvx:/work" -w /work/play-launcher "$soft_image" sh -c \
        'make all SDK=/work/sdk CROSS_COMPILE=arm-linux-gnueabi- PYTHON=python3 EXTRA_CFLAGS="-mfloat-abi=soft -no-pie" >/dev/null'
    cp "$out/rvx/play-launcher/build/play-launcher.rvx" "$here/play-launcher/build/play-launcher.rvx"
elif [ ! -f "$here/play-launcher/build/play-launcher.rvx" ]; then
    echo "build-app.sh: need RVX_SDK (rvx-sdk 2.21) to build play-launcher.rvx" >&2
    exit 1
fi
ls -la "$here/play-launcher/build/play-launcher.rvx"

echo "== 3/6 catalog and app assets"
python3 "$here/tools/make-play-catalog.py" --out "$here/vpod/assets/catalog.json"
mkdir -p "$here/vpod/assets" "$here/vpod-play/assets"
cp "$here/vpod/assets/catalog.json" "$here/vpod-play/assets/catalog.json"
cp "$root/firmware/guest/classic-2.0.5/reprise.bin" "$here/vpod/assets/reprise.bin"
cp "$root/firmware/guest/classic-2.0.5/reprise.bin" "$here/vpod-play/assets/reprise.bin"
cp "$out/runner/vpod-runner" "$here/vpod/assets/vpod-runner"
cp "$out/runner/vpod-runner" "$here/vpod-play/assets/vpod-runner"
cp "$here/play-launcher/build/play-launcher.rvx" "$here/vpod-play/assets/play-launcher.rvx"

echo "== 4/6 Beta 10 app SDK (origin/main sdk/)"
if [ ! -f "$out/sdk/sdk/y2app" ]; then
    git -C "$y2linux_repo" archive origin/main sdk | tar -x -C "$out/sdk"
fi
test -f "$out/sdk/sdk/y2app"
git -C "$y2linux_repo" log -1 --format='Y2Linux SDK: %h %s' origin/main

echo "== 5/6 y2app build + check for vpod and vpod-play"
if [ -n "${Y2_CC:-}" ] && command -v "$Y2_CC" >/dev/null 2>&1; then
    (cd "$here" && python3 "$out/sdk/sdk/y2app" build vpod && python3 "$out/sdk/sdk/y2app" check vpod)
    (cd "$here" && python3 "$out/sdk/sdk/y2app" build vpod-play && python3 "$out/sdk/sdk/y2app" check vpod-play)
else
    docker run --rm -v "$root:/repo" -v "$out/sdk:/sdk" -w /repo/platform/y2reborn-sdk -e Y2_CC=arm-linux-gnueabihf-gcc "$runner_image" sh -c \
        'python3 /sdk/sdk/y2app build vpod && python3 /sdk/sdk/y2app check vpod && python3 /sdk/sdk/y2app build vpod-play && python3 /sdk/sdk/y2app check vpod-play'
fi

echo "== 6/6 package Apps/vpod and Apps/vpod-play"
python3 - "$here" "$dist/vPod-Reborn-app-0.10.0-preview.20270101.zip" <<'PY'
import sys, zipfile, hashlib, os
from pathlib import Path
here = Path(sys.argv[1]); target = Path(sys.argv[2])
apps = {"vpod": here / "vpod/build/vpod", "vpod-play": here / "vpod-play/build/vpod-play"}
readme = """vPod and vPod Play for Y2Linux / Y2Reborn (Beta 10 app SDK, manifest schema 1)
==========================================================================
Copy the Apps folder to Internal Storage or the SD card of the player (or use
`y2app install`), then on the player hold Back on Home, choose vPod or
vPod Play and Install.

vPod      full iPod Classic (RepriseOS 2.0.5) on the vPod Classic engine.
vPod Play games only: boots RepriseOS on the Games screen locked to it;
          choosing a game launches it straight away; quitting a game stops
          the guest and returns to the game picker with Add more.

Permissions: full_access (the engine needs the player's storage and the
app's own drive; the player asks on Install) and sound.
"""
with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as z:
    for name, folder in apps.items():
        assert (folder / "manifest.json").is_file(), folder
        for path in sorted(folder.rglob("*")):
            if path.is_file():
                arc = f"Apps/{name}/{path.relative_to(folder).as_posix()}"
                z.write(path, arc)
    z.writestr("Reborn-vPod-README.txt", readme)
data = target.read_bytes()
print(f"{target}\n  size {len(data)} bytes  sha256 {hashlib.sha256(data).hexdigest()}")
for name, folder in apps.items():
    files = [p for p in folder.rglob("*") if p.is_file()]
    print(f"  Apps/{name}: {len(files)} files, {sum(p.stat().st_size for p in files)} bytes")
PY
