#!/bin/sh
# Build and run the live folder-as-FAT32-drive test.
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-folder-drive.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc $arm_flags -D_FILE_OFFSET_BITS=64 -O2 -Wall -Wextra -I"$here/../../runner" \
    "$here/test-folder-drive.c" "$here/../../runner/vdisk.c" -o "$tmp/test-folder-drive"
"$tmp/test-folder-drive"
