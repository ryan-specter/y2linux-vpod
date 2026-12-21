#!/bin/sh
# The guest's own /.rockbox, one folder per Rockbox build, on a real FAT32
# image with a partition table (the vPod's layout), for both 512-byte and
# 4096-byte FAT sectors. Compiles the runner's rb_root.c with the test's disk
# reader, so the code under test is the code the runtime ships.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
runner="$here/../../runner"
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if ! command -v mkfs.vfat >/dev/null 2>&1 || ! command -v mcopy >/dev/null 2>&1; then
    echo "test-rbroot-guest: mkfs.vfat and mtools are required" >&2
    exit 2
fi

cc -O2 -Wall -Wextra -std=gnu99 -I"$runner" -o "$tmp/test-rbroot-guest" \
    "$here/test-rbroot-guest.c" "$runner/rb_root.c"
cc -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -o "$tmp/iridium-rbroot" \
    "$poc/iridium-rbroot.c"

run_case() {
    bps=$1
    # A FAT32 filesystem with the stock build and two forks, each identifiable,
    # and one shared music folder. 300 MiB fits FAT32 with 4096-byte sectors;
    # one-sector clusters keep the same geometry for both sector sizes.
    fs="$tmp/fs-$bps.img"
    truncate -s 300M "$fs"
    mkfs.vfat -F 32 -S "$bps" -s 1 "$fs" >/dev/null 2>&1 || {
        echo "FAIL[$bps]: could not make FAT32 image" >&2
        exit 1
    }
    mkdir -p "$tmp/stock-$bps" "$tmp/alpha-$bps" "$tmp/beta-$bps" "$tmp/music-$bps"
    echo stock-build > "$tmp/stock-$bps/id.txt"
    echo alpha-build > "$tmp/alpha-$bps/id.txt"
    echo beta-build > "$tmp/beta-$bps/id.txt"
    echo shared > "$tmp/music-$bps/song.txt"
    # Enough long-named folders first that the root no longer fits one 512-byte
    # sector: the two exchanged entries then live in different root sectors or
    # clusters, which is the layout a write-back that mixes their fields corrupts.
    for i in $(seq -w 0 29); do
        mmd -i "$fs" "::/LongAlbumName$i"
    done
    mmd -i "$fs" ::/.rockbox ::/.rockbox-alpha ::/.rockbox-beta ::/Music
    mcopy -i "$fs" "$tmp/stock-$bps/id.txt" ::/.rockbox/id.txt
    mcopy -i "$fs" "$tmp/alpha-$bps/id.txt" ::/.rockbox-alpha/id.txt
    mcopy -i "$fs" "$tmp/beta-$bps/id.txt" ::/.rockbox-beta/id.txt
    mcopy -i "$fs" "$tmp/music-$bps/song.txt" ::/Music/song.txt

    disk="$tmp/disk-$bps.img"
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
        echo "FAIL[$bps]: the forks share a folder (alpha $a, beta $b)" >&2
        exit 1
    }

    # The shared folder is outside the exchange: both builds still see Music.
    mtype -i "$fs" ::/Music/song.txt | tr -d '\r\n' | grep -qx shared || {
        echo "FAIL[$bps]: the shared media folder changed" >&2
        exit 1
    }

    # An interrupted USB export leaves the drive's /.rockbox pointing at the
    # folder the computer was shown: podium-usb applies that with iridium-rbroot
    # and restores it when disk mode ends. The runtime must still give each build
    # its own folder, so the leftover swap cannot put one build in front of
    # another's settings.
    stacked_fs="$tmp/fs-stacked-$bps.img"
    cp "$fs" "$stacked_fs"
    IRIDIUM_RBROOT_STATE="$tmp/stack-$bps.state" "$tmp/iridium-rbroot" apply "$stacked_fs" .rockbox-alpha
    stacked="$tmp/disk-stacked-$bps.img"
    "$tmp/test-rbroot-guest" --make-disk "$stacked" "$stacked_fs"
    stacked_out=$("$tmp/test-rbroot-guest" "$stacked" .rockbox-beta fork)
    echo "$stacked_out" | grep -q "maps cluster $b at /.rockbox" || {
        echo "FAIL[$bps]: with a USB export swap pending, a build got the wrong folder: $stacked_out" >&2
        exit 1
    }
    [ "$(mtype -i "$stacked_fs" ::/.rockbox/id.txt | tr -d '\r\n')" = "alpha-build" ] || {
        echo "FAIL[$bps]: the pending export swap did not move the drive's /.rockbox" >&2
        exit 1
    }
    # The same volume behind a table that counts 4 KiB blocks (a real Classic's
    # layout, and the view a computer is shown): the build still gets its folder.
    disk4k="$tmp/disk4k-$bps.img"
    MBR_4K=1 "$tmp/test-rbroot-guest" --make-disk "$disk4k" "$fs"
    "$tmp/test-rbroot-guest" "$disk4k" .rockbox-alpha fork
    echo "test-rbroot-guest: bps=$bps ok"
}

for bps in 512 4096; do
    run_case "$bps"
done

echo "test-rbroot-guest: ok"
