#!/bin/sh
# package-nugget-y1.sh -- build & package vPod as a Nugget Y1 app (vpod_pkg.zip).
#
# Usage:
#   tools/package-nugget-y1.sh [--nugget-dir <path>] [--copy-to-nugget]
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
NUGGET_DIR="${NUGGET_DIR:-$root/../!nugget/main}"
COPY_TO_NUGGET=0

while [ $# -gt 0 ]; do
    case "$1" in
        --nugget-dir)
            NUGGET_DIR="$2"
            shift 2
            ;;
        --copy-to-nugget)
            COPY_TO_NUGGET=1
            shift
            ;;
        *)
            echo "package-nugget-y1: unknown option '$1'" >&2
            exit 1
            ;;
    esac
done

die() { echo "package-nugget-y1: $*" >&2; exit 1; }

if [ -n "${CROSS:-}" ]; then
    cross=$CROSS
elif command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1; then
    cross=arm-linux-gnueabihf-
elif command -v arm-none-linux-gnueabihf-gcc >/dev/null 2>&1; then
    cross=arm-none-linux-gnueabihf-
else
    die "no ARM cross-compiler found in PATH"
fi

CC="${cross}gcc"
STRIP="${cross}strip"

# 1. Build vPod binaries for nugget_y1
echo "[1/3] Building vPod for device=nugget_y1..."
PODIUM_NO_DOCKER=1 sh "$root/tools/build-poc.sh" --device nugget_y1

OUT_CACHE="$root/firmware/.cache/poc/nugget_y1"
DEV_DIR="$root/firmware/devices/nugget_y1"

# 2. Build y1-pcm-sink linked against Nugget's liby1.a
echo "[2/3] Building y1-pcm-sink against liby1 ($NUGGET_DIR)..."
LIBY1_A="$NUGGET_DIR/liby1/build/liby1.a"
LIBY1_INC="$NUGGET_DIR/liby1/include"
FDK_AAC_A="$NUGGET_DIR/liby1/third_party/fdk-aac/lib/libfdk-aac.a"
[ -f "$LIBY1_A" ] || die "liby1.a not found at $LIBY1_A (build liby1 in $NUGGET_DIR first)"

EXTRA_LIBS=""
if [ -f "$FDK_AAC_A" ]; then
    EXTRA_LIBS="$FDK_AAC_A -lstdc++"
fi

"$CC" -O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm \
    -D_FILE_OFFSET_BITS=64 -Wall -Wextra -I"$LIBY1_INC" \
    "$DEV_DIR/y1-pcm-sink.c" "$LIBY1_A" $EXTRA_LIBS -lpthread -lm \
    -o "$OUT_CACHE/y1-pcm-sink" || die "y1-pcm-sink failed to build"
"$STRIP" "$OUT_CACHE/y1-pcm-sink"

echo "[2b/3] Building podium-radio with liby1 Wi-Fi/Bluetooth backend..."
"$CC" -O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm \
    -D_FILE_OFFSET_BITS=64 -DIR_DEV_USE_LIBY1_RADIO=1 \
    -DIRIDIUM_DEVICE_HEADER=\"../devices/nugget_y1/device.h\" \
    -Wall -Wextra -I"$root/firmware/poc" -I"$LIBY1_INC" \
    "$root/firmware/poc/podium-radio.c" "$DEV_DIR/y1-radio-backend.c" \
    "$LIBY1_A" $EXTRA_LIBS -lpthread -lm \
    -o "$OUT_CACHE/podium-radio" || die "podium-radio failed to build"
"$STRIP" "$OUT_CACHE/podium-radio"

if [ -f "$NUGGET_DIR/kernel_mods/nugget_cntvct.c" ]; then
    echo "[2c/3] Building nugget_cntvct.ko kernel module (userspace CNTVCT)..."
    "$CC" -O2 -Wall -Wextra -marm -march=armv7-a -mfloat-abi=soft \
        -fno-stack-protector -fno-pic -mlong-calls -ffreestanding -nostdlib \
        -c "$NUGGET_DIR/kernel_mods/nugget_cntvct.c" \
        -o "$OUT_CACHE/nugget_cntvct.ko" || die "nugget_cntvct.ko failed to build"
fi
if [ -f "$NUGGET_DIR/kernel_mods/nugget_raw_gadget.c" ]; then
    echo "[2d/3] Building nugget_raw_gadget.ko kernel module (/dev/raw-gadget)..."
    "$CC" -O2 -Wall -Wextra -marm -march=armv7-a -mfloat-abi=soft \
        -fno-stack-protector -fno-pic -mlong-calls -ffreestanding -nostdlib \
        -c "$NUGGET_DIR/kernel_mods/nugget_raw_gadget.c" \
        -o "$OUT_CACHE/nugget_raw_gadget.ko" || die "nugget_raw_gadget.ko failed to build"
fi

# 3. Stage .vpod/ and zip into vpod_pkg.zip
echo "[3/3] Staging .vpod/ package..."
STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT

mkdir -p "$STAGE/.vpod/bin" "$STAGE/.vpod/guest/classic" "$STAGE/.vpod/guest/extensions" \
         "$STAGE/.vpod/logs" "$STAGE/.vpod/state" "$STAGE/.vpod/run" "$STAGE/.vpod/config"

cp -f "$DEV_DIR/APP_MANIFEST.NUG" "$STAGE/.vpod/APP_MANIFEST.NUG"
cp -f "$DEV_DIR/vpod" "$STAGE/.vpod/vpod"
chmod +x "$STAGE/.vpod/vpod"

if [ -f "$root/updater.png" ]; then
    cp -f "$root/updater.png" "$STAGE/.vpod/APP_ICN.PNG"
elif [ -f "$root/firmware/branding/updater-repriseos.png" ]; then
    cp -f "$root/firmware/branding/updater-repriseos.png" "$STAGE/.vpod/APP_ICN.PNG"
elif [ -f "$root/firmware/branding/updater-iridium.png" ]; then
    cp -f "$root/firmware/branding/updater-iridium.png" "$STAGE/.vpod/APP_ICN.PNG"
fi

for bin in podium-emulator podium-conduit podium-radio podium-library podium-flagdisk \
           y1-pcm-sink reprise-assemble iridium-ipsw iridium-fatmove \
           iridium-fatlabel iridium-screenshot; do
    if [ -f "$OUT_CACHE/$bin" ]; then
        cp -f "$OUT_CACHE/$bin" "$STAGE/.vpod/bin/$bin"
        chmod +x "$STAGE/.vpod/bin/$bin"
    fi
done
if [ -f "$OUT_CACHE/nugget_cntvct.ko" ]; then
    cp -f "$OUT_CACHE/nugget_cntvct.ko" "$STAGE/.vpod/bin/nugget_cntvct.ko"
fi
if [ -f "$OUT_CACHE/nugget_raw_gadget.ko" ]; then
    cp -f "$OUT_CACHE/nugget_raw_gadget.ko" "$STAGE/.vpod/bin/nugget_raw_gadget.ko"
fi

cp -f "$OUT_CACHE/runner-nugget_y1" "$STAGE/.vpod/guest/runner-nugget_y1"
chmod +x "$STAGE/.vpod/guest/runner-nugget_y1"

if [ -f "$root/firmware/guest/classic-2.0.5/reprise.bin" ]; then
    cp -f "$root/firmware/guest/classic-2.0.5/reprise.bin" "$STAGE/.vpod/guest/classic/reprise.bin"
fi
if [ -f "$root/firmware/guest/classic-2.0.5/osos.bin" ]; then
    cp -f "$root/firmware/guest/classic-2.0.5/osos.bin" "$STAGE/.vpod/guest/classic/osos-2.0.5.body"
fi
if [ -d "$root/firmware/guest/extensions" ]; then
    cp -f "$root/firmware/guest/extensions/"*.rvx "$STAGE/.vpod/guest/extensions/" 2>/dev/null || true
fi

# Build/cache minimal bootable Classic disk image (contains ]ih[ firmware
# partition + FAT32 data volume + RepriseOS extensions) so RepriseOS / iPod
# Classic 2.0.5 boots cleanly without getting stuck on "Starting iPod".
CLASSIC_DISK_CACHE="$root/firmware/.cache/classic/nugget-classic-disk.img"
if [ ! -s "$CLASSIC_DISK_CACHE" ]; then
    if [ ! -s "$root/firmware/.cache/classic/qemu/Firmware-38.9.0.5" ]; then
        echo "[*] Fetching iPod Classic 2.0.5 firmware partition (Firmware-38.9.0.5)..."
        python3 "$root/tools/fetch-classic-firmware" || echo "[!] Warning: could not fetch Firmware-38.9.0.5; classic-disk.img skipped" >&2
    fi
    if [ -s "$root/firmware/.cache/classic/qemu/Firmware-38.9.0.5" ]; then
        echo "[*] Building bootable Classic disk image (classic-disk.img)..."
        mkdir -p "$(dirname "$CLASSIC_DISK_CACHE")"
        RVX_ARG=""
        if command -v mmd >/dev/null 2>&1 && command -v mcopy >/dev/null 2>&1; then
            RVX_ARG="--rvx $root/firmware/guest/extensions"
        fi
        python3 "$root/tools/make-firmware-disk.py" "$CLASSIC_DISK_CACHE" \
            --minimal-data $RVX_ARG || \
            echo "[!] Warning: make-firmware-disk.py failed; classic-disk.img skipped" >&2
    fi
fi
if [ -s "$CLASSIC_DISK_CACHE" ]; then
    cp -f "$CLASSIC_DISK_CACHE" "$STAGE/.vpod/classic-disk.img"
fi

OUT_ZIP="$root/firmware/out/nugget_y1/vpod_pkg.zip"
mkdir -p "$(dirname "$OUT_ZIP")"
rm -f "$OUT_ZIP"
(cd "$STAGE" && zip -q -r "$OUT_ZIP" .vpod)
echo "[+] Packaged: $OUT_ZIP ($(du -h "$OUT_ZIP" | cut -f1))"

if [ "$COPY_TO_NUGGET" -eq 1 ] && [ -d "$NUGGET_DIR/dist" ]; then
    cp -f "$OUT_ZIP" "$NUGGET_DIR/dist/vpod_pkg.zip"
    echo "[+] Copied to: $NUGGET_DIR/dist/vpod_pkg.zip"
fi
