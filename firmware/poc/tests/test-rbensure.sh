#!/bin/sh
# Test iridium-rbensure against a fake vPod mount: every build uses the one
# visible .rockbox folder, installed from its internal template or migrated
# from a legacy .rockbox-<id> folder; the card keeps only one Rockbox folder,
# existing settings survive a repair of the same build, and switching builds
# replaces the whole tree.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

export tmp PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/vpod"
export IRIDIUM_RB_RUN="$tmp/run" IRIDIUM_RB_DATA="$tmp/data" IRIDIUM_RB_MOUNTS="$tmp/mounts"
unset IRIDIUM_RB_MOUNT IRIDIUM_RB_DISK IRIDIUM_RBENSURE_LOG ROCKBOX_ROOT ROCKBOX_BUILD fault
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
    echo "/dev/loop4 $2 vfat $mode,noatime 0 0" >"$tmp/mounts"
    echo /dev/loop4 >"$state"
    ;;
    umount)
    [ "$#" = 2 ] && [ -s "$tmp/mounts" ] || exit 2
    printf 'umount ' >>"$tmp/trace"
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

ro='ro umount '
rw='ro umount rw umount '

# Internal templates: every build carries the complete .rockbox tree.
for fid in ipod6g podbox rockpod; do
    mkdir -p "$tmp/data/rb/$fid/.rockbox/rocks" "$tmp/data/rb/$fid/.rockbox/themes"
    echo "$fid-build" >"$tmp/data/rb/$fid/.rockbox/rockbox.ipod"
    echo seed >"$tmp/data/rb/$fid/.rockbox/config.cfg"
    echo plugin >"$tmp/data/rb/$fid/.rockbox/rocks/addon.rock"
    echo theme >"$tmp/data/rb/$fid/.rockbox/themes/cabbiev2.cfg"
done

check() {
    want=$1 expected=$2
    shift 2
    : >"$tmp/trace"
    rc=0
    "$ensure" "$@" || rc=$?
    [ "$rc" = "$want" ] || fail "${fault:-boot}: exit $rc, wanted $want"
    [ "$(cat "$tmp/trace")" = "$expected" ] || fail "${fault:-boot}: trace is '$(cat "$tmp/trace")', wanted '$expected'"
    [ ! -s "$tmp/mounts" ] && [ ! -e "$(cat "$tmp/dir")" ] || fail "mount leaked"
    [ "$(cat "$card/Music/song.mp3")" = song ] || fail "media changed"
    [ -z "$(find "$card" -name '.rbcopy.*')" ] || fail "stage leaked"
    unset fault
}

# No .rockbox and no template yet: nothing to repair, boot continues.
check 0 "$ro" default
check 1 "$ro" --retry default

# Install Rockbox 6G into an empty card from its template.
ROCKBOX_BUILD=ipod6g check 0 "$rw" ipod6g
[ "$(cat "$card/.rockbox/rockbox.ipod")" = ipod6g-build ] || fail "ipod6g was not installed"
[ -s "$card/.rockbox/rocks/addon.rock" ] || fail "ipod6g template is incomplete"
[ ! -e "$card/.rockbox-ipod6g" ] || fail "a visible .rockbox-ipod6g folder appeared"

# A healthy same-build card is left alone (no rw mount, no stamp touch).
echo owner >"$card/.rockbox/config.cfg"
rm -f "$tmp/data/vpod-sync.stamp"
ROCKBOX_BUILD=ipod6g check 0 "$ro" ipod6g
[ ! -e "$tmp/data/vpod-sync.stamp" ] || fail "healthy boot invalidated snapshots"

# A missing theme is repaired, while the owner's config and boot file stay.
rm -f "$card/.rockbox/themes/cabbiev2.cfg"
ROCKBOX_BUILD=ipod6g check 0 "$rw" ipod6g
[ -s "$card/.rockbox/themes/cabbiev2.cfg" ] || fail "missing theme not repaired"
[ "$(cat "$card/.rockbox/config.cfg")" = owner ] || fail "theme repair replaced settings"
rm -rf "$card/.rockbox/rocks"
ROCKBOX_BUILD=ipod6g check 0 "$rw" ipod6g
[ -s "$card/.rockbox/rocks/addon.rock" ] || fail "missing folder not repaired"
[ "$(cat "$card/.rockbox/config.cfg")" = owner ] || fail "folder repair replaced settings"

# Switching to PodBox replaces .rockbox whole; only one Rockbox folder remains.
ROCKBOX_BUILD=podbox check 0 "$rw" podbox
[ "$(cat "$card/.rockbox/rockbox.ipod")" = podbox-build ] || fail "podbox build did not replace .rockbox"
[ "$(cat "$card/.rockbox/config.cfg")" = seed ] || fail "old build settings leaked into podbox"
[ -z "$(find "$card" -maxdepth 1 -name '.rockbox-*' -print)" ] || fail "per-build folder remained"

# A legacy .rockbox-rockpod keeps its owner settings when migrated to .rockbox;
# the old per-build folders (selected or not) are removed.
echo ipod6g-build >"$card/.rockbox/rockbox.ipod"
mkdir -p "$card/.rockbox-rockpod/rocks"
echo rockpod-build >"$card/.rockbox-rockpod/rockbox.ipod"
echo custom >"$card/.rockbox-rockpod/config.cfg"
echo user >"$card/.rockbox-rockpod/rocks/user.rock"
mkdir -p "$card/.rockbox-ipod6g"
echo stale >"$card/.rockbox-ipod6g/rockbox.ipod"
ROCKBOX_BUILD=rockpod check 0 "$rw" rockpod
[ "$(cat "$card/.rockbox/rockbox.ipod")" = rockpod-build ] || fail "legacy rockpod folder was not migrated"
[ "$(cat "$card/.rockbox/config.cfg")" = custom ] || fail "migration lost the owner's settings"
[ "$(cat "$card/.rockbox/rocks/user.rock")" = user ] || fail "migration lost the owner's plugin"
[ -z "$(find "$card" -maxdepth 1 -name '.rockbox-*' -print)" ] || fail "legacy folders remained after migration"

# Old per-build folders are cleaned even when .rockbox is already healthy.
mkdir -p "$card/.rockbox-podbox"
echo stale >"$card/.rockbox-podbox/rockbox.ipod"
ROCKBOX_BUILD=rockpod check 0 "$rw" rockpod
[ ! -e "$card/.rockbox-podbox" ] || fail "stale legacy folder remained"
[ "$(cat "$card/.rockbox/rockbox.ipod")" = rockpod-build ] || fail "healthy .rockbox changed"

# Old 56-byte wireless openers are removed from card and template; the real
# add-on of the same name stays.
for dir in "$card/.rockbox" "$tmp/data/rb/rockpod/.rockbox"; do
    mkdir -p "$dir/rocks/apps"
    for name in iridium wireless; do head -c 56 /dev/zero >"$dir/rocks/apps/$name.rock"; done
    echo keep >"$dir/rocks/apps/wi-fi.rock"
done
rm -f "$tmp/data/vpod-sync.stamp"
ROCKBOX_BUILD=rockpod check 0 "$rw" rockpod
for dir in "$card/.rockbox" "$tmp/data/rb/rockpod/.rockbox"; do
    [ ! -e "$dir/rocks/apps/iridium.rock" ] && [ ! -e "$dir/rocks/apps/wireless.rock" ] || fail "old opener stayed"
    [ -f "$dir/rocks/apps/wi-fi.rock" ] || fail "real add-on was removed"
done
[ -e "$tmp/data/vpod-sync.stamp" ] || fail "card change did not invalidate snapshots"

# A missing template while .rockbox is healthy does not damage the card.
mv "$tmp/data/rb/rockpod/.rockbox" "$tmp/rockpod-template"
ROCKBOX_BUILD=rockpod check 0 "$ro" rockpod
[ -s "$card/.rockbox/rockbox.ipod" ] || fail "healthy card was damaged without a template"
mv "$tmp/rockpod-template" "$tmp/data/rb/rockpod/.rockbox"

# Invalid build names are refused, and mount failures are safe.
check 2 "" "bad;touch $tmp/data/logs/injected"
check 2 "" "../../other"
[ ! -e "$tmp/data/logs/injected" ] || fail "invalid name evaluated"
fault=deny-ro check 0 "ro " ipod6g
fault=deny-rw check 0 "ro umount rw " podbox
fault=copy check 1 "ro umount rw umount " ipod6g 2>/dev/null || fail "copy failure leaked"
fault=runner check 1 "" ipod6g
mkdir -p "$tmp/data/rb/noir/.rockbox"
echo x >"$tmp/data/rb/noir/.rockbox/rockbox.ipod"
rm -rf "$card/.rockbox"
ROCKBOX_BUILD=noir check 0 "$rw" noir
[ "$(cat "$card/.rockbox/rockbox.ipod")" = x ] || fail "custom build template was not installed"

echo "test-rbensure: PASS"
