#!/bin/sh
# Test iridium-rbroot FAT32 root directory swap & restore against a real FAT32 image.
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

img="$tmp/vpod.img"
dd if=/dev/zero of="$img" bs=1M count=34 >/dev/null 2>&1
mkfs.vfat -F 32 "$img" >/dev/null 2>&1

mkdir -p "$tmp/stock" "$tmp/podbox"
echo "stock-build" > "$tmp/stock/id.txt"
echo "podbox-build" > "$tmp/podbox/id.txt"
mmd -i "$img" ::/.rockbox ::/.rockbox-podbox
mcopy -i "$img" "$tmp/stock/id.txt" ::/.rockbox/id.txt
mcopy -i "$img" "$tmp/podbox/id.txt" ::/.rockbox-podbox/id.txt

export IRIDIUM_RBROOT_STATE="$tmp/rbroot.state"

# Apply swap for rockbox-podbox.
"$tmp/iridium-rbroot" apply "$img" .rockbox-podbox
got=$(mtype -i "$img" ::/.rockbox/id.txt | tr -d '\r\n')
[ "$got" = "podbox-build" ] || { echo "FAIL: expected podbox-build at /.rockbox, got $got" >&2; exit 1; }
other=$(mtype -i "$img" ::/.rockbox-podbox/id.txt | tr -d '\r\n')
[ "$other" = "stock-build" ] || { echo "FAIL: expected stock-build at /.rockbox-podbox, got $other" >&2; exit 1; }

# Idempotent repeat must keep podbox-build active.
"$tmp/iridium-rbroot" apply "$img" .rockbox-podbox
got2=$(mtype -i "$img" ::/.rockbox/id.txt | tr -d '\r\n')
[ "$got2" = "podbox-build" ] || { echo "FAIL: repeat apply toggled unexpectedly ($got2)" >&2; exit 1; }

# Restore must put stock back at /.rockbox and remove state file.
"$tmp/iridium-rbroot" restore "$img"
rest=$(mtype -i "$img" ::/.rockbox/id.txt | tr -d '\r\n')
[ "$rest" = "stock-build" ] || { echo "FAIL: expected stock-build after restore, got $rest" >&2; exit 1; }
[ ! -e "$IRIDIUM_RBROOT_STATE" ] || { echo "FAIL: state file remained after restore" >&2; exit 1; }

echo "test-rbroot: ok"
