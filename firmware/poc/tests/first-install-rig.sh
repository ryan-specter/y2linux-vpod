#!/bin/sh
# What a new owner does, run with the package they flash: put a card in, choose
# Mac or Windows, let the Y2 restart, start the iPod.
#
# usage (root, an arm64 or x86 Linux machine with qemu-arm registered for
# chroots, the loop, hfsplus, vfat and exfat drivers and ~3 GB free; it is not
# part of test-all):
#   first-install-rig.sh PACKAGE.zip RUNNER WORK [CASE ...]
#
# PACKAGE.zip  a first-install zip; its own Y2ROOT.img and Y2DATA.img are used
# RUNNER       a runner built for this machine (see tools/test-classic-ui)
# WORK         an empty directory for the images, logs and frames
#
# Each case is a player flashed with the package. Its system image runs in a
# chroot on a stand-in microSD card (a loop device at /dev/mmcblk1), in mount,
# process and network namespaces of its own:
#   mac, windows  a blank card: the set-up wizard's request, the restart that
#                 prepares the card (S02iridium-split), the start that installs
#                 RepriseOS on it (S90conduit), then the iPod
#   wiped, wiped-mac
#                 the windows (or mac) card again, as RepriseOS left it, in a
#                 player whose data was erased: the card is used as it is, under
#                 its own name, with no question asked
#   erase-mac, erase-windows
#                 vPod Drive > Erase for Mac (or Windows) on the card as it is
#                 then, with the player's shared folder open as it always is
#   pulled, pulled-mac
#                 the windows (or mac) card after a lost battery: marked open,
#                 with damage in it. The start repairs it and keeps its files
#   cut           a blank card whose set-up is stopped after 1, 3, 6 and 12 s.
#                 The next start either finds a complete iPod or offers the
#                 set-up again, and that second set-up works. Killed processes,
#                 not a lost supply: what Linux had not written yet is not lost
#   swap          one player, two cards: the windows card, then the mac one,
#                 then the windows one again. Each starts as the iPod it is
#   no-card       no card: nothing is prepared and the player says so
# The iPod is the package's own RepriseOS in RUNNER on the package's own view
# of the card. It passes when it draws its interface and names no missing disk.
# Daemons, radio and USB tools are stubs: they need the player.
set -eu
zip=${1:?package zip}
runner=${2:?runner for this machine}
work=${3:?work directory}
shift 3
[ $# -gt 0 ] || set -- mac wiped-mac pulled-mac windows wiped pulled swap cut erase-mac erase-windows no-card
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }
[ "$(id -u)" = 0 ] || fail "needs root"
mkdir -p "$work"
work=$(CDPATH= cd -- "$work" && pwd)
# Free the stand-in cards, also those of a run that stopped halfway.
free() {
    for l in $(losetup -a | grep -F -e "$work/card-" -e "(/mmcblk1p" | cut -d: -f1); do losetup -d "$l" 2>/dev/null || :; done
}
trap free EXIT
free

if [ ! -s "$work/Y2ROOT.img" ]; then
    python3 - "$zip" "$work" <<'PY'
import os, sys, zipfile
z, out = zipfile.ZipFile(sys.argv[1]), sys.argv[2]
for n in z.namelist():
    if os.path.basename(n) not in ("Y2ROOT.img", "Y2DATA.img"):
        continue
    with z.open(n) as f, open(os.path.join(out, os.path.basename(n)), "wb") as g:
        while c := f.read(1 << 20):
            g.seek(len(c), 1) if not any(c) else g.write(c)
        g.truncate(z.getinfo(n).file_size)
PY
fi
modprobe -a loop hfsplus vfat exfat nls_utf8 2>/dev/null || :
mkdir -p "$work/lower"
mountpoint -q "$work/lower" || mount -o loop,ro "$work/Y2ROOT.img" "$work/lower"

# --- inside the player ------------------------------------------------------
# Runs in the namespaces: $1 the case's folder, $2 its card (or none), $3 the
# request of the restart (or none).
cat > "$work/player.sh" <<'EOF'
set -eu
c=$1 card=$2 request=$3 r=$1/root
mount --make-rprivate /
mount -t overlay overlay -o "lowerdir=$c/../lower,upperdir=$c/upper,workdir=$c/wk" "$r"
mount -o loop "$c/data.img" "$r/data"
mount -t proc proc "$r/proc"
mount -t tmpfs run "$r/run"
mount -t tmpfs tmp "$r/tmp"
mount -t tmpfs dev "$r/dev"
mkdir -p "$r/run/reborn-splash" "$r/media/sd"
for n in "null 1 3" "zero 1 5" "full 1 7" "random 1 8" "urandom 1 9" "tty 5 0"; do
    set -- $n; mknod -m 666 "$r/dev/$1" c "$2" "$3"
done
ln -s /proc/self/fd "$r/dev/fd"
: > "$r/dev/kmsg"
mknod "$r/dev/loop-control" c 10 237
for i in 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do mknod "$r/dev/loop$i" b 7 "$i"; done
mount -t sysfs -o ro sysfs "$r/sys" 2>/dev/null || mount --rbind /sys "$r/sys"
# The kernel's lists of disks, with the stand-in card added as the Y2 has it.
mirror() {
    mount -t tmpfs m "$r/$1"
    for l in /"$1"/*; do ln -s "$(readlink "$l")" "$r/$1/${l##*/}"; done
}
mirror sys/block
mirror sys/class/block
mkdir -p "$r/sys/block/mmcblk0/device" "$c/hfs"
echo MMC > "$r/sys/block/mmcblk0/device/type"
if [ -d "$r/sys/module/hfsplus" ]; then     # the Y2 loads the fixed driver
    echo iridium-1 > "$c/hfs/version"
    mount --bind "$c/hfs" "$r/sys/module/hfsplus"
fi
nodes() {
    for n in 1 2; do
        s=/sys/class/block/${card##*/}p$n d=$r/dev/mmcblk1p$n
        if v=$(cat "$s/dev" 2>/dev/null); then      # a new table gives new numbers
            [ "$v" = "$(cat "$c/node$n" 2>/dev/null)" ] && [ -b "$d" ] ||
                { rm -f "$d"; mknod "$d" b "${v%:*}" "${v#*:}"; echo "$v" > "$c/node$n"; }
            mkdir -p "$r/sys/class/block/mmcblk1p$n"
            cat "$s/size" > "$r/sys/class/block/mmcblk1p$n/size"
        elif [ -b "$d" ]; then rm -f "$d"; fi
    done
}
if [ "$card" != none ]; then
    v=$(cat "/sys/class/block/${card##*/}/dev")
    mknod "$r/dev/mmcblk1" b "${v%:*}" "${v#*:}"
    mkdir -p "$r/sys/block/mmcblk1/device"
    echo SD > "$r/sys/block/mmcblk1/device/type"
    echo 1b534d30303030301012345678016900 > "$r/sys/block/mmcblk1/device/cid"
    cat "/sys/class/block/${card##*/}/size" > "$r/sys/block/mmcblk1/size"
    nodes
    ( while :; do nodes; sleep 0.05; done ) 2>/dev/null &
fi
# What only the player has: a stub that says it was called.
printf '#!/bin/sh\necho "${0##*/} $*" >> /data/podium/logs/stubs.log\n' > "$r/tmp/stub"
for p in usr/bin/podium-conduit usr/bin/podium-usbd usr/bin/podium-thermal usr/bin/podium-radio \
         usr/bin/umtprd usr/sbin/dropbear sbin/insmod sbin/modprobe sbin/reboot \
         etc/init.d/S50dropbear etc/init.d/S41y2-connectivity; do
    [ -e "$r/$p" ] || [ -L "$r/$p" ] || continue
    rm -f "$r/$p"; cp "$r/tmp/stub" "$r/$p"; chmod 755 "$r/$p"
done
rm -f "$r/usr/sbin/y2-platform"
printf '#!/bin/sh\necho "\\"state\\": \\"Ready\\""\n' > "$r/usr/sbin/y2-platform"
chmod 755 "$r/usr/sbin/y2-platform"
ip link set lo up 2>/dev/null || :
ip link add usb0 type dummy 2>/dev/null || :
mkdir -p "$r/data/podium/logs"
y2() { chroot "$r" /bin/sh -c "$1"; }

case $request in cut*)                      # the battery goes while the card is prepared
    secs=${request#cut} request=${request#* } secs=${secs%% *}
    printf "user=Ryan\nplayer=Ryan's Y2\nhost=%s\npct=80\nfirmware=reprise\n" "${request##* }" \
        > "$r/data/podium/onboarding"
    echo "$request" > "$r/data/podium/split-request"
    y2 "/etc/init.d/S02iridium-split start" > "$c/s02.log" 2>&1 &
    sleep "$secs"
    kill -9 -1
    sleep 1
    exit 0;;
esac
case $request in stage\ *)                  # the restart that prepares the card
    printf "user=Ryan\nplayer=Ryan's Y2\nhost=%s\npct=80\nfirmware=reprise\n" "${request##* }" \
        > "$r/data/podium/onboarding"
    echo "$request" > "$r/data/podium/split-request"
    y2 "/etc/init.d/S02iridium-split start" > "$c/s02.log" 2>&1 || :
    cp "$r/data/podium/split-result" "$c/split-result" 2>/dev/null || :
esac
# The platform mounts the card's own partition at /media/sd before S90.
if [ -b "$r/dev/mmcblk1p1" ]; then
    mount "$r/dev/mmcblk1p1" "$r/media/sd" 2>/dev/null || echo "note: p1 did not mount" >> "$c/s90.log"
fi
y2 "/etc/init.d/S90conduit start" >> "$c/s90.log" 2>&1 || echo "S90conduit: status $?" >> "$c/s90.log"
for i in $(seq 1 600); do                   # its library scan is detached
    [ -e "$r/run/iridium/vpod-sync.lock" ] || break
    sleep 0.5
done
case $request in
erase\ *)                                   # format_page() of the Iridium menu
    [ "${request#* }" = mac ] && how=--mac || how=
    y2 "iridium-format-vpod $how --yes" > "$c/format.log" 2>&1 || echo "format: status $?" >> "$c/problems"
esac
case $request in stage\ *)                  # the wizard's last step
    y2 "iridium-vpod name \"Ryan's Y2\"; iridium-profile save" > "$c/name-set" 2>&1 || :
esac
y2 "iridium-vpod name --card" > "$c/name" 2>&1 || :
y2 "podium-drive path" > "$c/path" 2>&1 || :
y2 "podium-drive fs" > "$c/fs" 2>&1 || :
y2 "iridium-split card-info" > "$c/card-info" 2>&1 || :
if grep -q '^/dev/' "$c/path"; then
    # What the front end does before it starts the iPod: the library, the card
    # released, the view of it (it builds the view first; the order of those
    # two makes no difference to either).
    y2 "iridium-reprise-sync apply" > "$c/reprise-sync.log" 2>&1 || echo "reprise-sync: status $?" >> "$c/problems"
    y2 "IRIDIUM_VPOD_ALLOW_EMULATOR=1 iridium-vpod sync" > "$c/sync.log" 2>&1 || echo "vpod sync: status $?" >> "$c/problems"
    y2 "iridium-vpod unshare" > "$c/unshare.log" 2>&1 || echo "unshare: status $?" >> "$c/problems"
    y2 "podium-drive classic-view" > "$c/view.log" 2>&1 || echo "classic-view: status $?" >> "$c/problems"
    # Read the card as another machine would, not through the player's tools.
    read -r type offset < "$c/fs"
    mkdir -p "$c/card"
    if mount -t "$type" -o "ro,loop,offset=$offset" "$r/dev/mmcblk1p2" "$c/card" 2>> "$c/problems"; then
        ( cd "$c/card" && find . -maxdepth 3 | sort ) > "$c/files"
        umount "$c/card"
    fi
    [ -s "$c/problems" ] || rm -f "$c/problems"
fi
cp -a "$r/data/podium/logs" "$c/player-logs" 2>/dev/null || :
sync
umount "$r/media/sd" 2>/dev/null || :
rm -rf "$c/out"; mkdir -p "$c/out"
cp "$r/data/podium/classic-view/real/"* "$c/out/" 2>/dev/null || :
cp "$r/data/podium/fw-38.9.0.5" "$c/out/fw" 2>/dev/null || :
cp "$r/data/podium/guest/classic/reprise.bin" "$r/data/podium/guest/classic/image-patches/"* "$c/out/" 2>/dev/null || :
EOF

# --- each case ---------------------------------------------------------------
player() {          # player CASE CARD REQUEST [CASE]: one start of a freshly flashed
    c=$work/$1      # player, or of the player of that earlier CASE as it was left
    rm -rf "${c:?}"
    mkdir -p "$c/upper" "$c/wk" "$c/root"
    if [ -n "${4:-}" ]; then
        mv "$work/$4/data.img" "$c/data.img"
    else
        cp --sparse=always "$work/Y2DATA.img" "$c/data.img"
    fi
    unshare -m -p -n -f --kill-child sh "$work/player.sh" "$c" "$2" "$3" > "$c/player.log" 2>&1 ||
        { tail -n 20 "$c/player.log"; fail "$1: the player's own scripts did not run"; }
}

boot() {            # boot CASE CARD: RepriseOS on the player's view of the card
    c=$work/$1 o=$work/$1/out
    [ -s "$o/classic.extents" ] || { cat "$c/problems" "$c/view.log" 2>/dev/null; fail "$1: the iPod has no drive"; }
    sed -e "s#/data/podium/classic-view/real/#$o/#g; s#/data/podium/fw-38.9.0.5#$o/fw#g; s#/dev/mmcblk1p#${2}p#g; s#/dev/mmcblk1#$2#g" \
        "$o/classic.extents" > "$o/extents.host"
    grep -v '^#' "$o/extents.host" | while read -r _ _ store _; do
        [ -r "$store" ] || { echo "$store" > "$c/lost"; break; }
    done
    [ ! -e "$c/lost" ] || fail "$1: the view names $(cat "$c/lost"), which is not there"
    rm -f "$c/frames.fifo"
    python3 "$root/tools/frame-capture" read "$c/frames.fifo" --frames 400 --timeout 200 --min-colors 1 \
        --out "$c/frames" --json "$c/frames.json" > "$c/capture.log" 2>&1 &
    cap=$!
    sleep 0.5
    # Select on the language page, then the main menu, Music and back.
    ( sleep 70; for k in '\n' '\0' e e '\n' '\0' M m; do printf "$k"; sleep 3; done; sleep 40 ) |
    RUNNER_TMP="$c/" VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 VPOD_USB_VBUS=0 \
        IMAGE_PATCHES="$(ls "$o"/*.patch 2>/dev/null | head -n 1)" FRAMES_FIFO="$c/frames.fifo" \
        DISK_EXTENTS="$o/extents.host" DISK_WRITE=1 PODIUM_DISK_BYTES="$(cat "$o/classic-view.size")" \
        timeout 160 "$runner" "$o/reprise.bin" "$o/classic-view.img" > "$c/runner.log" 2>&1 || :
    kill "$cap" 2>/dev/null || :
    wait "$cap" 2>/dev/null || :
    if grep -qaE "OS PANIC|FATAL|DATA ABORT|no partition carries" "$c/runner.log"; then
        grep -aE "OS PANIC|FATAL|DATA ABORT|no partition carries" "$c/runner.log" | head -n 3
        fail "$1: RepriseOS stopped"
    fi
    n=$(find "$c/frames" -name '*.ppm' 2>/dev/null | wc -l)
    [ "$n" -gt 5 ] || { tail -n 5 "$c/runner.log" "$c/capture.log"; fail "$1: RepriseOS drew $n frames"; }
    python3 - "$c/frames" <<'PY' || fail "$1: RepriseOS drew no interface"
import glob, sys
best = 0
for f in sorted(glob.glob(sys.argv[1] + "/*.ppm"))[-40:]:
    d = open(f, "rb").read()[-320 * 240 * 3:]
    best = max(best, len({d[i:i + 3] for i in range(0, len(d), 3)}))
print(f"  {best} colours on the richest of the last frames")
sys.exit(best < 64)
PY
    # Keep the logs and frames; the player's images would fill the disk.
    rm -rf "${c:?}/upper" "${c:?}/wk" "${c:?}/data.img" "$o/fw"
    echo "PASS: $1: RepriseOS starts from the card ($n frames)"
}

checks() {          # checks CASE: what the card must hold before the iPod starts
    c=$work/$1
    [ ! -e "$c/problems" ] || { cat "$c/problems" "$c"/format.log "$c"/view.log "$c"/reprise-sync.log "$c"/sync.log 2>/dev/null | tail -n 12; fail "$1: preparing the iPod failed"; }
    for f in ./iPod_Control/iTunes/iTunesDB ./iPod_Control/Device/SysInfo ./iPod_Control/Device/SysInfoExtended \
             ./iPod_Control/Music ./Reprise/Extensions/usb-debug.rvx; do
        grep -qx "$f" "$c/files" || { cat "$c/files" | head -n 30; fail "$1: the card has no $f"; }
    done
    grep -q '^split ' "$c/card-info" || fail "$1: Iridium would offer to set this card up again: $(cat "$c/card-info")"
    echo "PASS: $1: $(cat "$c/fs"), an iPod to a computer, $(grep -c 'Extensions/.*rvx' "$c/files") extensions"
}

damage() {          # damage CARD: what a card pulled out of a running player looks like
    python3 -I - "$1"p2 <<'PY'
import struct, sys
f = open(sys.argv[1], "r+b")
b = f.read(1536)
if b[82:87] == b"FAT32":            # still open, and clusters no file owns
    bps, _, rsv, nfat = struct.unpack_from("<HBHB", b, 11)
    size, count = struct.unpack_from("<I", b, 36)[0], struct.unpack_from("<I", b, 32)[0]
    f.seek(65); f.write(b"\x01")
    at = min(count // b[13], size * bps // 4) - 100
    for n in range(nfat):
        f.seek((rsv + n * size) * bps + at * 4)
        f.write(struct.pack("<III", at + 1, at + 2, 0x0FFFFFFF))
else:                               # HFS+ in a Mac's map: not unmounted, one free block too many
    f.seek(0); head = f.read(64 << 20)
    vh = head.find(b"H+\x00\x04")
    assert vh > 0, "no HFS+ volume"
    attr, free = struct.unpack_from(">I", head, vh + 4)[0], struct.unpack_from(">I", head, vh + 48)[0]
    f.seek(vh + 4); f.write(struct.pack(">I", attr & ~0x100))
    f.seek(vh + 48); f.write(struct.pack(">I", free + 1))
PY
}

for case_ in "$@"; do
    case $case_ in
    mac|windows)
        img=$work/card-$case_.img
        rm -f "$img"; truncate -s 4G "$img"
        card=$(losetup -f --show -P "$img")
        player "$case_" "$card" "stage 80 $case_"
        [ "$(head -n 1 "$work/$case_/split-result" 2>/dev/null)" = "Your card is ready" ] ||
            { tail -n 12 "$work/$case_/s02.log"; losetup -d "$card"; fail "$case_: $(cat "$work/$case_/split-result" 2>/dev/null)"; }
        checks "$case_"
        boot "$case_" "$card"
        losetup -d "$card";;
    wiped|wiped-mac)
        img=$work/card-windows.img
        [ "$case_" = wiped ] || img=$work/card-mac.img
        [ -s "$img" ] || fail "$case_ needs the card of the mac or windows case first"
        card=$(losetup -f --show -P "$img")
        player "$case_" "$card" none
        checks "$case_"
        grep -qx "Ryan's Y2" "$work/$case_/name" || fail "$case_: set-up would ask for a name: $(cat "$work/$case_/name")"
        echo "PASS: $case_: the card keeps its name"
        boot "$case_" "$card"
        losetup -d "$card";;
    pulled|pulled-mac)
        img=$work/card-windows.img
        [ "$case_" = pulled ] || img=$work/card-mac.img
        [ -s "$img" ] || fail "$case_ needs the card of the mac or windows case first"
        card=$(losetup -f --show -P "$img")
        damage "$card"
        player "$case_" "$card" none
        checks "$case_"
        grep -rqsi repair "$work/$case_/player-logs" || fail "$case_: nothing repaired the card"
        echo "PASS: $case_: the card was repaired and its files are there"
        boot "$case_" "$card"
        losetup -d "$card";;
    swap)
        [ -s "$work/card-windows.img" ] && [ -s "$work/card-mac.img" ] || fail "swap needs the mac and windows cases first"
        last=
        for n in 1:windows:vfat 2:mac:hfsplus 3:windows:vfat; do
            which=${n#*:} kind=${n##*:} which=${which%%:*}
            card=$(losetup -f --show -P "$work/card-$which.img")
            player "swap${n%%:*}" "$card" none $last
            last=swap${n%%:*}
            checks "$last"
            grep -q "^$kind " "$work/$last/fs" || fail "$last: the player uses the wrong card: $(cat "$work/$last/fs")"
            grep -qx "Ryan's Y2" "$work/$last/name" || fail "$last: the card lost its name: $(cat "$work/$last/name")"
            size=$(cat "$work/$last/out/classic-view.size")
            grep -q "$(awk 'NR > 1 && !/^#/ { print $1; exit }' "$work/$last/out/classic.extents")" "$work/$last/out/classic.extents" &&
                [ "${size:-0}" -gt 0 ] || fail "$last: no iPod drive for this card"
            [ "$last" = swap3 ] || losetup -d "$card"
        done
        echo "PASS: swap: each card starts as the iPod it is"
        boot swap3 "$card"
        losetup -d "$card";;
    cut)
        for secs in 1 3 6 12; do
            img=$work/card-cut.img
            rm -f "$img"; truncate -s 4G "$img"
            card=$(losetup -f --show -P "$img")
            player cut "$card" "cut$secs stage 80 windows"
            losetup -d "$card"; card=$(losetup -f --show -P "$img")
            player cut-next "$card" none
            if grep -q '^/dev/' "$work/cut-next/path"; then
                checks cut-next
                echo "PASS: cut after $secs s: the next start finishes the set-up"
            else
                player cut-again "$card" "stage 80 windows"
                checks cut-again
                echo "PASS: cut after $secs s: the set-up is offered again and works"
            fi
            [ "$secs" = 12 ] || losetup -d "$card"
        done
        last=cut-next; [ -s "$work/cut-next/out/classic.extents" ] || last=cut-again
        boot "$last" "$card"
        losetup -d "$card";;
    erase-*)
        [ -s "$work/card-windows.img" ] || fail "$case_ needs the windows case first"
        card=$(losetup -f --show -P "$work/card-windows.img")
        player "$case_" "$card" "erase ${case_#erase-}"
        checks "$case_"
        case "$case_:$(cat "$work/$case_/fs")" in
        erase-mac:hfsplus\ *|erase-windows:vfat\ *) ;;
        *) fail "$case_: the card is $(cat "$work/$case_/fs")";;
        esac
        boot "$case_" "$card"
        losetup -d "$card";;
    no-card)
        player no-card none none
        ! grep -q '^/dev/' "$work/no-card/path" || fail "no-card: a drive was found: $(cat "$work/no-card/path")"
        [ ! -s "$work/no-card/out/classic.extents" ] || fail "no-card: an iPod drive was made"
        echo "PASS: no-card: no drive is offered";;
    *) fail "unknown case $case_";;
    esac
done
echo "first-install-rig: ok"
