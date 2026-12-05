#!/bin/sh
# The guest's own /.rockbox, one folder per Rockbox build, on a real FAT32
# image with a partition table (the vPod's layout). Compiles the runner's
# rb_root.c with the test's disk reader, so the code under test is the code the
# runtime ships.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
runner="$here/../../runner"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if ! command -v mkfs.vfat >/dev/null 2>&1 || ! command -v mcopy >/dev/null 2>&1; then
    echo "test-rbroot-guest: mkfs.vfat and mtools are required" >&2
    exit 2
fi

cc -O2 -Wall -Wextra -std=gnu99 -I"$runner" -o "$tmp/test-rbroot-guest" \
    "$here/test-rbroot-guest.c" "$runner/rb_root.c"

# A FAT32 filesystem with the stock build and two forks, each identifiable, and
# one shared music folder.
fs="$tmp/fs.img"
dd if=/dev/zero of="$fs" bs=1M count=34 >/dev/null 2>&1
mkfs.vfat -F 32 "$fs" >/dev/null 2>&1
mkdir -p "$tmp/stock" "$tmp/alpha" "$tmp/beta" "$tmp/music"
echo stock-build > "$tmp/stock/id.txt"
echo alpha-build > "$tmp/alpha/id.txt"
echo beta-build > "$tmp/beta/id.txt"
echo shared > "$tmp/music/song.txt"
# Enough long-named folders first that the root no longer fits one sector: the
# two exchanged entries then live in different sectors of the root's cluster
# chain, which is the layout a write-back that mixes their fields corrupts.
for i in $(seq -w 0 29); do
    mmd -i "$fs" "::/LongAlbumName$i"
done
mmd -i "$fs" ::/.rockbox ::/.rockbox-alpha ::/.rockbox-beta ::/Music
mcopy -i "$fs" "$tmp/stock/id.txt" ::/.rockbox/id.txt
mcopy -i "$fs" "$tmp/alpha/id.txt" ::/.rockbox-alpha/id.txt
mcopy -i "$fs" "$tmp/beta/id.txt" ::/.rockbox-beta/id.txt
mcopy -i "$fs" "$tmp/music/song.txt" ::/Music/song.txt

disk="$tmp/disk.img"
"$tmp/test-rbroot-guest" --make-disk "$disk" "$fs"

"$tmp/test-rbroot-guest" "$disk" .rockbox stock
"$tmp/test-rbroot-guest" "$disk" .rockbox-alpha fork
"$tmp/test-rbroot-guest" "$disk" .rockbox-beta fork
"$tmp/test-rbroot-guest" "$disk" .rockbox-missing missing
# The same build on the layout where the two entries are in different sectors
# (beta's entry is past the sector alpha's is in).
"$tmp/test-rbroot-guest" "$disk" .rockbox-beta fork-cross

# The two forks must land on different folders: alpha's and beta's own.
a=$("$tmp/test-rbroot-guest" "$disk" .rockbox-alpha fork | sed -n 's/.*maps cluster \([0-9]*\) .*/\1/p')
b=$("$tmp/test-rbroot-guest" "$disk" .rockbox-beta fork-cross | sed -n 's/.*maps cluster \([0-9]*\) .*/\1/p')
[ -n "$a" ] && [ -n "$b" ] && [ "$a" != "$b" ] || {
    echo "FAIL: the forks share a folder (alpha $a, beta $b)" >&2
    exit 1
}

# The shared folder is outside the exchange: both builds still see Music.
mtype -i "$fs" ::/Music/song.txt | tr -d '\r\n' | grep -qx shared || {
    echo "FAIL: the shared media folder changed" >&2
    exit 1
}

# An interrupted USB export leaves the drive's /.rockbox pointing at the folder
# the computer was shown: podium-usb applies that with iridium-rbroot and
# restores it when disk mode ends. The runtime must still give each build its
# own folder, so the leftover swap cannot put one build in front of another's
# settings. The mapping reads the folders' cluster numbers from the disk for
# every exchange, which is what makes that true.
poc=$(cd "$here/.." && pwd)
cc -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -o "$tmp/iridium-rbroot" \
    "$poc/iridium-rbroot.c"
stacked_fs="$tmp/fs-stacked.img"
cp "$fs" "$stacked_fs"
IRIDIUM_RBROOT_STATE="$tmp/stack.state" "$tmp/iridium-rbroot" apply "$stacked_fs" .rockbox-alpha
stacked="$tmp/disk-stacked.img"
"$tmp/test-rbroot-guest" --make-disk "$stacked" "$stacked_fs"
stacked_out=$("$tmp/test-rbroot-guest" "$stacked" .rockbox-beta fork)
echo "$stacked_out" | grep -q "maps cluster $b at /.rockbox" || {
    echo "FAIL: with a USB export swap pending, a build got the wrong folder: $stacked_out" >&2
    exit 1
}
[ "$(mtype -i "$stacked_fs" ::/.rockbox/id.txt | tr -d '\r\n')" = "alpha-build" ] || {
    echo "FAIL: the pending export swap did not move the drive's /.rockbox" >&2
    exit 1
}

echo "test-rbroot-guest: ok"
