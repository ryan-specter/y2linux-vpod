#!/bin/sh
# Smoke-test the wasm runner build without a browser.
# Builds the same runner sources for Node (NODERAWFS) and checks that the
# compiled WebAssembly reaches the guest interpreter boot line using osos.bin.
# Needs Docker (emscripten/emsdk:latest) and node on PATH.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
runner="$root/firmware/runner"
out="$here/.node"
fw="${VPOD_WEB_OSOS:-$root/firmware/guest/classic-2.0.5/osos.bin}"

sources="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c s5l8702.c alac.c uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c"
flags='-O1 -std=gnu99 -D_FILE_OFFSET_BITS=64 -D"__builtin___clear_cache(a,b)=((void)0)" -I.'
link='-sINITIAL_MEMORY=536870912 -sALLOW_MEMORY_GROWTH=0 -sENVIRONMENT=node -sNODERAWFS=1 -sINVOKE_RUN=1 -sEXPORTED_FUNCTIONS=_main,_malloc,_free'

[ -f "$fw" ] || { echo "missing firmware: $fw" >&2; exit 2; }
mkdir -p "$out"
if [ -n "${EMCC:-}" ]; then
    (cd "$runner" && $EMCC $flags $sources $link -o "$out/vpod-runner.js")
else
    docker run --rm -v "$root":/src -w /src/firmware/runner "${EMCC_IMAGE:-emscripten/emsdk:latest}" \
        sh -c "emcc $flags $sources $link -o /src/${out#"$root"/}/vpod-runner.js"
fi
log=$(mktemp)
trap 'rm -f "$log"' EXIT
if timeout 8 node "$out/vpod-runner.js" "$fw" >"$log" 2>&1; then :; fi
cat "$log"
grep -q 'cpu: host interpreter' "$log" || { echo "FAIL: wasm runner did not reach the interpreter boot line" >&2; exit 1; }
grep -q 'S5L8702 cold boot at 08000000' "$log" || { echo "FAIL: wasm runner did not load the guest image" >&2; exit 1; }
echo "PASS: wasm runner boots guest interpreter (frames posted to page; input/audio still pending)"
