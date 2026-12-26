#!/bin/sh
# The whole set-up of a blank card, with the Y2's own ARM tools on a real
# block device: what a new owner's card goes through before the iPod starts.
#
# usage (root, a machine or privileged container with loop devices and the
# hfsplus driver; not part of test-all):
#   setup-card-rig.sh mac|windows OUT.img [CARD_MB]
#
# Steps: a blank card, iridium-split stage (the wizard's request), the iPod
# folders a computer looks for, the first RepriseOS install
# (iridium-reprise-sync), a song and a playlist folder written as the YouTube
# and game tools do, and a check of the file system after each step. The
# finished card is left in OUT.img for booting. Nothing outside OUT.img and
# /tmp is written except the tool's own state under a scratch /data/podium.
set -eu
export IRIDIUM_SPLIT_MIN_CARD_MB=0    # the images here are small
fmt=${1:?mac or windows}
img=${2:?output image}
mb=${3:-1536}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
root=$(CDPATH= cd -- "$poc/../.." && pwd)
hfs=$root/firmware/.cache/hfsprogs-build/out
guest=$root/firmware/guest/classic-2.0.5
state=$(mktemp -d /tmp/setup-card.XXXXXX)
loop=
part=
fail() { echo "FAIL: $*" >&2; exit 1; }
finish() {
    [ -z "$part" ] || rm -f "${loop:?}p1" "${loop:?}p2"
    for l in $(losetup -a | grep -F "$img" | cut -d: -f1); do losetup -d "$l" 2>/dev/null || :; done
    rm -rf "${state:?}"
}
trap finish EXIT
[ "$(id -u)" = 0 ] || fail "needs root"
[ ! -e /data/podium/guest ] || fail "this machine has a real /data/podium"

rm -f "$img"
truncate -s "${mb}M" "$img"
loop=$(losetup -f --show -P "$img")
# The driver the Y2 loads is the fixed one; this kernel's own is 64-bit or has
# no high memory, where the fault does not exist. Say so to the tools.
echo iridium-1 > "$state/hfs-driver"
printf 'exit 0\n' > "$state/quiet"
chmod 755 "$state/quiet"
export IRIDIUM_HFS_DRIVER="$state/hfs-driver" IRIDIUM_VPOD="$poc/iridium-vpod" \
    IRIDIUM_MKFS_HFS="$hfs/mkfs.hfsplus" IRIDIUM_FSCK_HFS="$hfs/fsck.hfsplus" \
    IRIDIUM_MKFS_FAT="$poc/mkfs.fat" IRIDIUM_FATLABEL="$poc/iridium-fatlabel" \
    IRIDIUM_SPLIT_STATE="$state/split" IRIDIUM_ONBOARDING_FILE="$state/onboarding" \
    IRIDIUM_PODIUM_USB="$poc/podium-usb" IRIDIUM_PODIUM_LIBRARY="$poc/podium-library" IRIDIUM_VOLUME_MANIFEST="$state/manifest" \
    IRIDIUM_SPLIT_MIN_SIDE=262144 IRIDIUM_SPLIT_CARD="$loop" IRIDIUM_SPLIT_ALLOW_LOOP=1 PATH="$hfs:$PATH"
printf "user=Ryan\nplayer=Ryan's Y2\nhost=%s\npct=70\nfirmware=reprise\n" "$fmt" > "$state/onboarding"

# A container has no udev: make the partition nodes when the table appears.
nodes() {
    partprobe "$loop" 2>/dev/null || blockdev --rereadpt "$loop" 2>/dev/null || :
    for n in 1 2; do
        dev=$(cat "/sys/class/block/${loop##*/}p$n/dev" 2>/dev/null) || continue
        [ -b "${loop}p$n" ] || mknod "${loop}p$n" b "${dev%:*}" "${dev#*:}"
    done
}
( for i in $(seq 1 300); do nodes; sleep 0.1; done ) &
watcher=$!
part=1
sh "$poc/iridium-split" stage 70 "$fmt" > "$state/stage.log" 2>&1 || { kill "$watcher"; cat "$state/stage.log"; fail "set-up did not finish"; }
kill "$watcher" 2>/dev/null || :
nodes
tail -n 2 "$state/stage.log"
[ -b "${loop}p2" ] || fail "no iPod partition"
export IRIDIUM_VPOD_DEV="${loop}p2"

check() {       # check STEP: the file system is clean and has the iPod's folders
    m=$(mktemp -d "$state/m.XXXXXX")
    off=$(sh "$poc/iridium-vpod" offset 2>/dev/null) || off=
    [ -n "$off" ] || fail "$1: the iPod volume was not found"
    l=$(losetup -f --show -o "$off" "${loop}p2")
    if [ "$fmt" = mac ]; then
        "$hfs/fsck.hfsplus" -f -n "$l" > "$state/fsck" 2>&1 && grep -q "appears to be OK" "$state/fsck" ||
            { cat "$state/fsck"; losetup -d "$l"; fail "$1: the Mac volume is damaged"; }
    else
        fsck.fat -n "$l" > "$state/fsck" 2>&1 || { cat "$state/fsck"; losetup -d "$l"; fail "$1: the FAT32 volume is damaged"; }
    fi
    losetup -d "$l"
    sh "$poc/iridium-vpod" mount "$m" ro 2>"$state/why" >/dev/null || fail "$1: $(cat "$state/why")"
    for f in $need; do [ -e "$m/$f" ] || { find "$m" | head -40; sh "$poc/iridium-vpod" umount "$m" >/dev/null 2>&1; fail "$1: $f is missing"; }; done
    sh "$poc/iridium-vpod" umount "$m" >/dev/null
    rmdir "$m"
    echo "PASS: $1"
}
need="iPod_Control/iTunes/iTunesDB iPod_Control/Device/SysInfo iPod_Control/Music"
check "set up: a computer sees an iPod"

mkdir -p "$state/none"
IRIDIUM_REPRISE_SEED="$guest/extensions" IRIDIUM_REPRISE_BODY="$guest/reprise.bin" IRIDIUM_GAMES="$state/none" \
    sh "$poc/iridium-reprise-sync" apply > "$state/sync.log" 2>&1 || { cat "$state/sync.log"; fail "RepriseOS did not install"; }
need="$need Reprise/Firmware/reprise.bin Reprise/Extensions/youtube-music.rvx Reprise/Extensions/usb-debug.rvx"
check "RepriseOS installed"

# What YouTube Music and Get Games write: nested folders, files, a rename.
m=$(mktemp -d "$state/w.XXXXXX")
sh "$poc/iridium-vpod" mount "$m" rw >/dev/null 2>"$state/why" || fail "music: $(cat "$state/why")"
mkdir -p "$m/Music/YTMusic/Artist One" "$m/Reprise/Games/20000/Resources"
i=0
while [ "$i" -lt 60 ]; do
    i=$((i + 1))
    head -c $((i * 1500)) /dev/urandom > "$m/Music/YTMusic/Artist One/Song number $i.m4a"
    mkdir -p "$m/iPod_Control/Music/F$((i % 50))"
done
mv "$m/Music/YTMusic/Artist One/Song number 7.m4a" "$m/Music/YTMusic/Artist One/A longer name for song 7.m4a"
rm "$m/Music/YTMusic/Artist One/Song number 8.m4a"
sum=$(cd "$m" && find Music -type f | sort | xargs -d '\n' cat | sha256sum)
sh "$poc/iridium-vpod" umount "$m" >/dev/null || fail "the volume did not unmount"
check "songs and games written"
sh "$poc/iridium-vpod" mount "$m" ro >/dev/null
[ "$(cd "$m" && find Music -type f | sort | xargs -d '\n' cat | sha256sum)" = "$sum" ] || fail "the songs read back differently"
sh "$poc/iridium-vpod" umount "$m" >/dev/null
echo "PASS: the songs read back the same"
echo "setup-card-rig: ok ($fmt, $img)"
