#!/bin/sh
# Verify a repacked BOOTIMG/RECOVERY pair and prove the two pack paths agree.
#
# The source release is the platform's own first-install folder.  The test
# copies its boot images, patches them with the normal writer and with the
# built-in fallback, compares those bytes with the shipped build, and finally
# runs firmware/boot_image_check.py.  It skips cleanly when the large cache or
# output is absent; those are release inputs, not source-controlled files.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
SOURCE=${BOOT_IMAGE_SOURCE:-"$ROOT/firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install"}
BUILT=${BOOT_IMAGE_BUILT:-"$ROOT/firmware/out/iridium-9353-guide/Iridium-1.0.0-beta.9.3.53-r4-first-flash"}
ZIP=${BOOT_IMAGE_ZIP:-"$BUILT.zip"}

if [ ! -f "$SOURCE/BOOTIMG.img" ] || [ ! -f "$SOURCE/RECOVERY.img" ] \
        || [ ! -f "$BUILT/BOOTIMG.img" ] || [ ! -f "$BUILT/RECOVERY.img" ]; then
    echo "SKIP test-boot-image: build inputs or output are absent"
    exit 0
fi

TMP=$(mktemp -d "${TMPDIR:-/tmp}/y2-boot-image.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
mkdir -p "$TMP/normal" "$TMP/fallback"
cp "$SOURCE/BOOTIMG.img" "$SOURCE/RECOVERY.img" "$TMP/normal/"
cp "$SOURCE/BOOTIMG.img" "$SOURCE/RECOVERY.img" "$TMP/fallback/"

SEQ=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["iridium"]["update_sequence"])' \
      "$BUILT/manifest.json")
echo "boot image test: sequence $SEQ"

pack() {
    # $1 is the destination folder; $2 is the update sequence.  The normal
    # writer is selected unless IRIDIUM_Y2LINUX_TOOLS is set by the caller.
    # Export it explicitly: a leading assignment on a shell-function call is
    # not guaranteed to reach the commands the function starts.
    if [ -n "${IRIDIUM_Y2LINUX_TOOLS:-}" ]; then
        export IRIDIUM_Y2LINUX_TOOLS
    fi
    python3 - "$ROOT" "$1" "$2" <<'PY'
import pathlib
import sys

root, out, seq = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), int(sys.argv[3])
sys.path.insert(0, str(root / "firmware"))
import iridium_channel

for name in ("BOOTIMG", "RECOVERY"):
    iridium_channel.patch_boot(out / f"{name}.img", seq, 0x1000000)
PY
}

pack "$TMP/normal" "$SEQ"
IRIDIUM_Y2LINUX_TOOLS="$TMP/no-y2linux-tools" pack "$TMP/fallback" "$SEQ"
# Prove the fallback was actually selected; otherwise the byte comparison
# above would only compare the normal writer with itself.
IRIDIUM_Y2LINUX_TOOLS="$TMP/no-y2linux-tools" python3 - "$ROOT" <<'PY'
import pathlib
import sys
sys.path.insert(0, str(pathlib.Path(sys.argv[1]) / "firmware"))
import iridium_channel
assert not (iridium_channel.UPDATE_TOOLS / "build" / "bootimage.py").is_file(), \
    "fallback test did not select the built-in packer"
PY
unset IRIDIUM_Y2LINUX_TOOLS

for part in BOOTIMG RECOVERY; do
    cmp "$TMP/normal/$part.img" "$BUILT/$part.img"
    cmp "$TMP/fallback/$part.img" "$TMP/normal/$part.img"
done
echo "PASS test-boot-image: normal and fallback writers reproduce the shipped images"

python3 "$ROOT/firmware/boot_image_check.py" --source "$SOURCE" --built "$BUILT" --zip "$ZIP"

# Repackaging an earlier Iridium folder is a supported input shape.  Its splash
# is already branded; patching must be idempotent and the next revision must
# reproduce byte-for-byte.
EARLIER=${BOOT_IMAGE_EARLIER:-"$ROOT/firmware/out/iridium-9353/Iridium-1.0.0-beta.9.3.53-r1-first-flash"}
NEXT=${BOOT_IMAGE_NEXT:-"$ROOT/firmware/out/iridium-9353-forks/Iridium-1.0.0-beta.9.3.53-r2-first-flash"}
if [ -f "$EARLIER/BOOTIMG.img" ] && [ -f "$NEXT/BOOTIMG.img" ]; then
    mkdir "$TMP/earlier"
    cp "$EARLIER/BOOTIMG.img" "$EARLIER/RECOVERY.img" "$TMP/earlier/"
    pack "$TMP/earlier" 21002
    for part in BOOTIMG RECOVERY; do
        cmp "$TMP/earlier/$part.img" "$NEXT/$part.img"
    done
    python3 "$ROOT/firmware/boot_image_check.py" --source "$EARLIER" --built "$NEXT" --zip "$NEXT.zip"
    echo "PASS test-boot-image: earlier-Iridium source repacks reproducibly"
else
    echo "SKIP earlier-Iridium source: r1/r2 outputs are absent"
fi
echo "PASS test-boot-image"
