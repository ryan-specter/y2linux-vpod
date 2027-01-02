#!/bin/sh
# A song must sound the same after a game as before it. Runs the ARM decoder the runner
# links (firmware/runner/faad), so it needs an ARM compiler and an ARM processor or QEMU:
# elsewhere it starts itself in the image VPOD_ARM_IMAGE.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
if ! command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1; then
    exec docker run --rm -v "$root":/src "${VPOD_ARM_IMAGE:-vpod-arm:latest}" sh /src/firmware/poc/tests/test-aac-songs.sh
fi
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cd "$here"
# The model's other parts are not used here: dropping them leaves nothing to stub.
arm-linux-gnueabihf-gcc -std=gnu99 -O2 -static -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,-Ttext-segment=0x30000000 -I"$root/firmware/runner" \
    test-aac-songs.c "$root/firmware/runner/alac.c" "$root"/firmware/runner/faad/*.o -lm -o "$out"
"$out"
