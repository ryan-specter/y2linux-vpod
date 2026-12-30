#!/bin/sh
# Build the vPod browser target: copies the static iPod Classic shell to
# build/ and compiles the Classic runner to WebAssembly with Emscripten.
#
#   sh platform/web/build.sh            (uses Docker emscripten/emsdk:latest)
#   EMCC=emcc sh platform/web/build.sh  (uses a local Emscripten SDK)
#
# Environment:
#   VPOD_WEB_OUT   output directory (default: platform/web/build)
#   EMCC_IMAGE     Docker image (default: emscripten/emsdk:latest)
#
# The runner is built for the host interpreter path: there is no ARM64/x86-64
# host JIT inside wasm32, so Performance and Accurate modes both use the
# interpreter; the shell shows that limit honestly.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
runner="$root/firmware/runner"
out="${VPOD_WEB_OUT:-$here/build}"
mkdir -p "$out"

# Source list matches platform/macos/build.sh (Classic runner, host build).
sources="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c s5l8702.c uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c"

common_flags='-O2 -std=gnu99 -D_FILE_OFFSET_BITS=64 -D"__builtin___clear_cache(a,b)=((void)0)" -I.'
# 512 MB initial memory holds guest DRAM/IRAM plus the runner's own image and
# stack in one wasm32 linear memory; no growth so guest pointers stay fixed.
link_flags='-sINITIAL_MEMORY=536870912 -sALLOW_MEMORY_GROWTH=0 -sMODULARIZE=1 -sEXPORT_NAME=createVpodRunner -sENVIRONMENT=worker -sINVOKE_RUN=0 -sFORCE_FILESYSTEM=1 -sEXPORTED_FUNCTIONS=_main,_malloc,_free -sEXPORTED_RUNTIME_METHODS=FS_createDataFile,ccall,cwrap,UTF8ToString,stringToUTF8,lengthBytesUTF8,HEAPU32'

echo "vpod-web: compiling Classic runner to WebAssembly"
if [ -n "${EMCC:-}" ]; then
    (cd "$runner" && $EMCC $common_flags $sources $link_flags -o "$out/vpod-runner.js")
else
    docker run --rm -v "$root":/src -w /src/firmware/runner "${EMCC_IMAGE:-emscripten/emsdk:latest}" \
        sh -c "emcc $common_flags $sources $link_flags -o /src/${out#"$root"/}/vpod-runner.js"
fi

for asset in index.html styles.css app.js worker.js; do
    cp "$here/$asset" "$out/$asset"
done
echo "vpod-web: built $out (serve with: python3 -m http.server -d $out 8080)"
