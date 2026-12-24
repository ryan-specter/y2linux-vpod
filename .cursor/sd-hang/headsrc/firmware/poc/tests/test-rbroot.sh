#!/bin/sh
# Test iridium-rbroot FAT32 root directory swap & restore against a real FAT32
# image, with both 512-byte and 4096-byte FAT sectors (the guest's new cards
# use 4096-byte sectors).
# Uses Docker (dosfstools + mtools + gcc) if mkfs.vfat/mcopy are unavailable on host.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
root=$(cd "$here/../../.." && pwd)

if [ -z "${IRIDIUM_TEST_IN_CONTAINER:-}" ] && { ! command -v mkfs.vfat >/dev/null 2>&1 || ! command -v mcopy >/dev/null 2>&1; }; then
    exec docker run --rm -v "$root":/src -w /src -e IRIDIUM_TEST_IN_CONTAINER=1 debian:bookworm sh -c \
        'apt-get update -qq >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq gcc dosfstools mtools >/dev/null && sh /src/firmware/poc/tests/test-rbroot.sh'
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -o "$tmp/iridium-rbroot" "$poc/iridium-rbroot.c"

for bps in 512 4096; do
    img="$tmp/vpod-$bps.img"
    # 4096-byte FAT32 needs 65525 clusters; 300 MiB with 4 KiB clusters fits.
    truncate -s 300M "$img"
    mkfs.vfat -F 32 -S "$bps" -s 1 "$img" >/dev/null 2>&1 || {
        echo "FAIL: could not make $bps-byte FAT32 image" >&2
        exit 1
    }

    mkdir -p "$tmp/stock-$bps" "$tmp/podbox-$bps"
    echo "stock-build" > "$tmp/stock-$bps/id.txt"
    echo "podbox-build" > "$tmp/podbox-$bps/id.txt"
    mmd -i "$img" ::/.rockbox ::/.rockbox-podbox
    mcopy -i "$img" "$tmp/stock-$bps/id.txt" ::/.rockbox/id.txt
    mcopy -i "$img" "$tmp/podbox-$bps/id.txt" ::/.rockbox-podbox/id.txt

    export IRIDIUM_RBROOT_STATE="$tmp/rbroot-$bps.state"

    # Apply swap for rockbox-podbox.
    "$tmp/iridium-rbroot" apply "$img" .rockbox-podbox
    got=$(mtype -i "$img" ::/.rockbox/id.txt | tr -d '\r\n')
    [ "$got" = "podbox-build" ] || { echo "FAIL[$bps]: expected podbox-build at /.rockbox, got $got" >&2; exit 1; }
    other=$(mtype -i "$img" ::/.rockbox-podbox/id.txt | tr -d '\r\n')
    [ "$other" = "stock-build" ] || { echo "FAIL[$bps]: expected stock-build at /.rockbox-podbox, got $other" >&2; exit 1; }

    # Idempotent repeat must keep podbox-build active.
    "$tmp/iridium-rbroot" apply "$img" .rockbox-podbox
    got2=$(mtype -i "$img" ::/.rockbox/id.txt | tr -d '\r\n')
    [ "$got2" = "podbox-build" ] || { echo "FAIL[$bps]: repeat apply toggled unexpectedly ($got2)" >&2; exit 1; }

    # Restore must put stock back at /.rockbox and remove state file.
    "$tmp/iridium-rbroot" restore "$img"
    rest=$(mtype -i "$img" ::/.rockbox/id.txt | tr -d '\r\n')
    [ "$rest" = "stock-build" ] || { echo "FAIL[$bps]: expected stock-build after restore, got $rest" >&2; exit 1; }
    [ ! -e "$IRIDIUM_RBROOT_STATE" ] || { echo "FAIL[$bps]: state file remained after restore" >&2; exit 1; }
    echo "test-rbroot: bps=$bps ok"
done

echo "test-rbroot: ok"
