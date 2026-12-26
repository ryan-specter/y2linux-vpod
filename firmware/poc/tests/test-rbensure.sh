#!/bin/sh
# Exercise startup through the vPod command interface with a fake mount table
# and card. The copy must happen between a successful rw mount and unmount.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/rbtest.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

export tmp PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/vpod"
export IRIDIUM_RB_RUN="$tmp/run" IRIDIUM_RB_DATA="$tmp/data" IRIDIUM_RB_MOUNTS="$tmp/mounts"
unset IRIDIUM_RB_MOUNT IRIDIUM_RB_DISK IRIDIUM_RBENSURE_LOG ROCKBOX_ROOT fault
disk=$tmp/data/disk
card=$tmp/card
ensure=$here/../iridium-rbensure
mkdir -p "$tmp/bin" "$tmp/data/logs" "$tmp/run/iridium" "$card/Music" "$disk"
printf 'song\n' > "$card/Music/song.mp3"

cat >"$IRIDIUM_VPOD" <<'SH'
#!/bin/sh
set -eu
[ "$VPOD_LOCKED" = 1 ]
state=$tmp/run/iridium/vpod$(printf %s "$2" | tr / _).loop
case "$1" in
mount)
    [ "$#" = 5 ] && [ "$4:$5" = 0:0 ] && [ ! -s "$tmp/mounts" ] || exit 2
    printf '%s ' "$3" >>"$tmp/trace"
    echo "$2" >"$tmp/dir"
    [ "${fault:-}" != "deny-$3" ] || exit 1
    rmdir "$2"
    mv "$tmp/card" "$2"
    mode=$3
    fs=vfat
    [ "${fault:-}" != readonly ] || mode=ro
    [ "${fault:-}" != mac ] || fs=hfsplus
    echo "/dev/loop4 $2 $fs $mode,noatime 0 0" >"$tmp/mounts"
    echo /dev/loop4 >"$state"
    [ "${fault:-}" != shared ] || echo shared >"$state"
    [ "${fault:-}" != busy-rw ] || [ "$3" != rw ] || touch "$tmp/run/podium-usb.disk"
    ;;
umount)
    [ "$#" = 2 ] && [ -s "$tmp/mounts" ] || exit 2
    printf 'umount ' >>"$tmp/trace"
    if [ "${fault:-}" = stuck ] && [ ! -e "$tmp/stuck" ]; then
        touch "$tmp/stuck"
        exit 0
    fi
    mv "$2" "$tmp/card"
    mkdir "$2"
    rm "$state"
    : >"$tmp/mounts"
    ;;
*) exit 2 ;;
esac
SH
cat >"$tmp/bin/cp" <<'SH'
#!/bin/sh
grep -q ' vfat rw,' "$tmp/mounts" || exit 2
[ "${fault:-}" != copy ] || exit 1
echo "$* " >>"$tmp/copies"
exec /bin/cp "$@"
SH
cat >"$tmp/bin/pidof" <<'SH'
#!/bin/sh
[ "$1" = runner-y2 ] && [ "${fault:-}" = runner ]
SH
if ! command -v flock >/dev/null; then
    printf '%s\n' '#!/bin/sh' '[ "$*" = "-n 8" ]' >"$tmp/bin/flock"
fi
chmod +x "$tmp/bin/"*

# Verify the mount lifecycle and card after each invocation, even failures.
check() {
    want=$1 expected=$2
    shift 2
    : >"$tmp/trace"
    rc=0
    "$ensure" "$@" || rc=$?
    [ "$rc" = "$want" ] || fail "${fault:-boot}: exit $rc, wanted $want"
    [ "$(cat "$tmp/trace")" = "$expected" ] || fail "${fault:-boot}: $(cat "$tmp/trace")"
    [ ! -s "$tmp/mounts" ] && [ ! -e "$(cat "$tmp/dir")" ] || fail "mount leaked"
    [ "$(cat "$card/Music/song.mp3")" = song ] || fail "media changed"
    [ -z "$(find "$card" -name '.rbcopy.*')" ] || fail "stage leaked"
    unset fault  # macOS sh retains assignments made before a function call.
}
ro='ro umount '
rw='ro umount rw umount '
check 0 "$ro" default
check 1 "$ro" --retry
for folder in .rockbox .rockbox-ipod6g .rockbox-podbox .rockbox-rockpod .rockbox-custom-1; do
    mkdir -p "$disk/$folder/rocks" "$disk/$folder/themes"
    echo "$folder" >"$disk/$folder/rockbox.ipod"
    echo seed >"$disk/$folder/config.cfg"
    echo plugin >"$disk/$folder/rocks/addon.rock"
    echo theme >"$disk/$folder/themes/cabbiev2.cfg"
done

check 0 "$rw"
echo owner >"$card/.rockbox/config.cfg"
echo current >"$card/.rockbox/rockbox.ipod"
rm "$tmp/data/vpod-sync.stamp"
check 0 "$ro" default
[ ! -e "$tmp/data/vpod-sync.stamp" ] || fail "healthy boot invalidated snapshots"
for id in ipod6g podbox rockpod custom-1; do
    export ROCKBOX_ROOT=.rockbox-$id
    check 0 "$rw"
    [ "$(cat "$card/$ROCKBOX_ROOT/rockbox.ipod")" = "$ROCKBOX_ROOT" ] || fail "wrong fork"
    check 0 "$ro"
done
[ "$(cat "$card/.rockbox/rockbox.ipod")" = current ] || fail "stock replaced"
export ROCKBOX_ROOT=.rockbox-rockpod
fork=$card/$ROCKBOX_ROOT
echo custom >"$fork/config.cfg"
echo user >"$fork/rocks/user.rock"
rm "$fork/rocks/addon.rock"
: >"$fork/rockbox.ipod"
check 0 "$rw" --retry
[ "$(cat "$fork/config.cfg")" = custom ] && [ "$(cat "$fork/rocks/user.rock")" = user ] &&
    [ -s "$fork/rocks/addon.rock" ] && [ -s "$fork/rockbox.ipod" ] || fail "partial fork repair"
[ "$(cat "$card/.rockbox/config.cfg")" = owner ] || fail "stock settings changed"
# A copy cut off after rockbox.ipod still has a boot file but no theme files.
rm -f "$fork/themes/cabbiev2.cfg"
check 0 "$rw"
[ "$(cat "$fork/themes/cabbiev2.cfg")" = theme ] || fail "partial theme folder not repaired"
[ "$(cat "$fork/config.cfg")" = custom ] || fail "theme repair replaced settings"
check 0 "$ro"
# Only the missing piece is copied, and the start page hears about it. The boot file that
# is there stays, also when the owner put another version on the card.
echo newer >"$fork/rockbox.ipod"
rm -r "$fork/themes"
: >"$tmp/copies"
check 0 "$rw" >"$tmp/said"
[ "$(wc -l <"$tmp/copies")" -eq 1 ] && grep -q '/themes ' "$tmp/copies" || fail "copied more than the missing folder"
[ "$(cat "$fork/rockbox.ipod")" = newer ] || fail "the boot file on the card was replaced"
grep -q '^@progress [0-9]* Copying Rockbox files$' "$tmp/said" || fail "the start page hears nothing"
# Without an internal copy of its own, the plain folder is not measured against another fork.
mv "$disk/.rockbox" "$tmp/stock"
echo extra >"$disk/$ROCKBOX_ROOT/only-in-this-fork"
echo extra >"$fork/only-in-this-fork"
check 0 "$ro"
[ ! -e "$card/.rockbox/only-in-this-fork" ] || fail "another fork's files went into the plain folder"
mv "$tmp/stock" "$disk/.rockbox"
rm -rf "$card/.rockbox"
mkdir "$card/.rockbox"
check 0 "$rw"
[ "$(cat "$card/.rockbox/rockbox.ipod")" = .rockbox ] || fail "empty stock not repaired"
# The old openers for the wireless pages go, from the card and from the internal copy. A
# file of the owner's with such a name stays.
for dir in "$fork" "$card/.rockbox" "$disk/$ROCKBOX_ROOT"; do
    mkdir -p "$dir/rocks/apps"
    for name in iridium wireless; do head -c 56 /dev/zero >"$dir/rocks/apps/$name.rock"; done
    echo "my own" >"$dir/rocks/apps/wifi-setup.rock"
    echo keep >"$dir/rocks/apps/wi-fi.rock"
done
rm -f "$tmp/data/vpod-sync.stamp"
check 0 "$rw"
for dir in "$fork" "$card/.rockbox" "$disk/$ROCKBOX_ROOT"; do
    [ "$(ls "$dir/rocks/apps" | tr '\n' ' ')" = "wi-fi.rock wifi-setup.rock " ] || fail "old openers: $(ls "$dir/rocks/apps")"
done
[ -e "$tmp/data/vpod-sync.stamp" ] || fail "a changed card kept its snapshots"
check 0 "$ro"

rm "$fork/rockbox.ipod"
fault=deny-ro check 0 'ro '
fault=deny-rw check 0 'ro umount rw '
fault='readonly' check 1 "$rw"
fault=shared check 1 "$ro"
fault=mac check 1 "$ro"
fault=stuck check 1 'ro umount umount '
fault=copy check 1 "$rw"
fault=busy-rw check 1 "$rw"
check 1 ''
rm "$tmp/run/podium-usb.disk"
fault=runner check 1 ''
for block in "$tmp/data/rb-usb-swap.state" "$tmp/run/iridium/vpod-sync.lock" "$tmp/run/iridium/vpod_other.loop"; do
    touch "$block"
    check 1 ''
    rm "$block"
done
check 2 '' "bad;touch $tmp/data/logs/injected"
check 2 '' '../../other'
[ ! -e "$tmp/data/logs/injected" ] || fail "invalid name evaluated"
[ ! -e "$fork/rockbox.ipod" ] && [ "$(cat "$fork/config.cfg")" = custom ] || fail "unsafe write"
ln -s "$card/Music/song.mp3" "$fork/rockbox.ipod"
check 0 "$ro"
rm "$fork/rockbox.ipod"
: >"$disk/$ROCKBOX_ROOT/rockbox.ipod"
check 0 "$ro"
[ ! -e "$fork/rockbox.ipod" ] || fail "empty seed installed"

echo "test-rbensure: PASS"