#!/bin/sh
# Test iridium-rbensure against a fake vPod mount and a folder drive: every
# build uses the one visible .rockbox folder, installed from its internal
# template or migrated from a legacy .rockbox-<id> folder; the card keeps
# only one Rockbox folder; settings, plugins and themes survive a repair of
# the same build and are saved/restored per build across switches (including
# the stock build's sibling backup), with missing template files filled in
# and rockbox.ipod refreshed from the template.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

export tmp PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/vpod"
export IRIDIUM_RB_RUN="$tmp/run" IRIDIUM_RB_DATA="$tmp/data" IRIDIUM_RB_MOUNTS="$tmp/mounts"
unset IRIDIUM_RB_MOUNT IRIDIUM_RB_DISK IRIDIUM_RBENSURE_LOG IRIDIUM_RB_FOLDER ROCKBOX_ROOT ROCKBOX_BUILD fault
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
if [ -z "${IRIDIUM_RB_FOLDER:-}" ]; then
    grep -q ' vfat rw,' "$tmp/mounts" || exit 2
fi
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

# --- Per-build user backups across switches ---
# A -> B saves A's settings, plugins and themes; B starts fresh from its
# template; B -> A restores A's user files, fills a missing template file and
# refreshes rockbox.ipod from A's template even if the backup had a stale one.
rm -rf "$card/.rockbox" "$tmp/data/rb/podbox/.rockbox.user"
ROCKBOX_BUILD=ipod6g check 0 "$rw" ipod6g
echo a-settings >"$card/.rockbox/config.cfg"
echo a-plugin >"$card/.rockbox/rocks/user.rock"
mkdir -p "$card/.rockbox/themes"
echo a-theme >"$card/.rockbox/themes/user.cfg"
ROCKBOX_BUILD=podbox check 0 "$rw" podbox
[ "$(cat "$tmp/data/rb-current")" = podbox ] || fail "build marker not updated on switch"
[ "$(cat "$card/.rockbox/config.cfg")" = seed ] || fail "podbox did not start from its template"
[ -d "$tmp/data/rb/ipod6g/.rockbox.user" ] || fail "ipod6g user backup missing"
[ "$(cat "$tmp/data/rb/ipod6g/.rockbox.user/config.cfg")" = a-settings ] || fail "backup lost settings"
[ "$(cat "$tmp/data/rb/ipod6g/.rockbox.user/rocks/user.rock")" = a-plugin ] || fail "backup lost plugin"
[ "$(cat "$tmp/data/rb/ipod6g/.rockbox.user/themes/user.cfg")" = a-theme ] || fail "backup lost theme"
[ ! -e "$tmp/data/rb/ipod6g/.rockbox.user/rockbox.ipod" ] || fail "backup kept the boot file"
echo b-settings >"$card/.rockbox/config.cfg"
echo b-plugin >"$card/.rockbox/rocks/user.rock"
rm -f "$tmp/data/rb/ipod6g/.rockbox.user/themes/cabbiev2.cfg"
echo stale >"$tmp/data/rb/ipod6g/.rockbox.user/rockbox.ipod"
echo ipod6g-build-2 >"$tmp/data/rb/ipod6g/.rockbox/rockbox.ipod"
ROCKBOX_BUILD=ipod6g check 0 "$rw" ipod6g
[ "$(cat "$tmp/data/rb-current")" = ipod6g ] || fail "build marker not updated on switch back"
[ "$(cat "$card/.rockbox/config.cfg")" = a-settings ] || fail "switch back lost settings"
[ "$(cat "$card/.rockbox/rocks/user.rock")" = a-plugin ] || fail "switch back lost plugin"
[ "$(cat "$card/.rockbox/themes/user.cfg")" = a-theme ] || fail "switch back lost theme"
[ "$(cat "$card/.rockbox/themes/cabbiev2.cfg")" = theme ] || fail "missing template file not filled"
[ "$(cat "$card/.rockbox/rockbox.ipod")" = ipod6g-build-2 ] || fail "boot file was not refreshed from template"
ROCKBOX_BUILD=podbox check 0 "$rw" podbox
[ "$(cat "$tmp/data/rb/podbox/.rockbox.user/config.cfg")" = b-settings ] || fail "podbox user state not saved"
[ "$(cat "$card/.rockbox/config.cfg")" = b-settings ] || fail "podbox state not restored"
[ "$(cat "$card/.rockbox/rocks/user.rock")" = b-plugin ] || fail "podbox plugin not restored"
[ "$(cat "$card/.rockbox/rockbox.ipod")" = podbox-build ] || fail "podbox boot file not from template"

# --- Stock build uses the sibling backup $RB_DIR/.rockbox.user ---
mkdir -p "$tmp/data/rb/.rockbox/rocks"
echo stock-build >"$tmp/data/rb/.rockbox/rockbox.ipod"
echo stock-seed >"$tmp/data/rb/.rockbox/config.cfg"
echo addon >"$tmp/data/rb/.rockbox/rocks/addon.rock"
# bash keeps a VAR=val prefix on a shell function; drop the build left by the
# previous check so this really selects the stock template.
unset ROCKBOX_BUILD fault
check 0 "$rw" default
[ "$(cat "$card/.rockbox/rockbox.ipod")" = stock-build ] || fail "stock template was not installed"
[ -f "$tmp/data/rb-current" ] && [ -z "$(cat "$tmp/data/rb-current")" ] || fail "stock marker is not blank"
echo stock-owner >"$card/.rockbox/config.cfg"
echo stock-plugin >"$card/.rockbox/rocks/user.rock"
ROCKBOX_BUILD=ipod6g check 0 "$rw" ipod6g
unset ROCKBOX_BUILD fault
[ "$(cat "$tmp/data/rb/.rockbox.user/config.cfg")" = stock-owner ] || fail "stock user state not saved"
[ "$(cat "$tmp/data/rb/.rockbox.user/rocks/user.rock")" = stock-plugin ] || fail "stock plugin not saved"
[ ! -e "$tmp/data/rb/.rockbox.user/rockbox.ipod" ] || fail "stock backup kept the boot file"
[ ! -e "$tmp/data/rb/stock" ] || fail "stock backup used a build folder"
check 0 "$rw" default
[ "$(cat "$card/.rockbox/config.cfg")" = stock-owner ] || fail "stock settings not restored"
[ "$(cat "$card/.rockbox/rocks/user.rock")" = stock-plugin ] || fail "stock plugin not restored"
[ "$(cat "$card/.rockbox/rockbox.ipod")" = stock-build ] || fail "stock boot file not from template"
# A healthy boot with no marker records the build without touching the card.
rm -f "$tmp/data/rb-current"
check 0 "$ro" default
[ -f "$tmp/data/rb-current" ] && [ -z "$(cat "$tmp/data/rb-current")" ] || fail "healthy boot did not record the stock build"

# --- Folder drive mode: operate on the card root, no iridium-vpod mount ---
folder=$tmp/folder
mkdir -p "$folder/Music" "$folder/.rockbox-podbox"
printf 'song\n' >"$folder/Music/song.mp3"
echo stale >"$folder/.rockbox-podbox/rockbox.ipod"
rm -rf "$tmp/data/rb/.rockbox.user" "$tmp/data/rb/ipod6g/.rockbox.user" "$tmp/data/rb/podbox/.rockbox.user"
IRIDIUM_RB_FOLDER="$folder" ROCKBOX_BUILD=ipod6g check 0 "" ipod6g
[ "$(cat "$folder/.rockbox/rockbox.ipod")" = ipod6g-build-2 ] || fail "folder drive did not install the template"
[ ! -e "$folder/.rockbox-podbox" ] || fail "folder drive kept a legacy folder"
[ "$(cat "$folder/Music/song.mp3")" = song ] || fail "folder drive touched media"
echo folder-user >"$folder/.rockbox/config.cfg"
mkdir -p "$folder/.rockbox/themes"
echo folder-theme >"$folder/.rockbox/themes/user.cfg"
IRIDIUM_RB_FOLDER="$folder" ROCKBOX_BUILD=podbox check 0 "" podbox
[ "$(cat "$folder/.rockbox/rockbox.ipod")" = podbox-build ] || fail "folder drive switch did not install podbox"
[ "$(cat "$tmp/data/rb/ipod6g/.rockbox.user/config.cfg")" = folder-user ] || fail "folder drive did not save outgoing user files"
IRIDIUM_RB_FOLDER="$folder" ROCKBOX_BUILD=ipod6g check 0 "" ipod6g
[ "$(cat "$folder/.rockbox/config.cfg")" = folder-user ] || fail "folder drive lost settings on switch back"
[ "$(cat "$folder/.rockbox/themes/user.cfg")" = folder-theme ] || fail "folder drive lost theme on switch back"
[ "$(cat "$folder/.rockbox/rockbox.ipod")" = ipod6g-build-2 ] || fail "folder drive did not refresh the boot file"
[ "$(cat "$folder/Music/song.mp3")" = song ] || fail "folder drive touched media on switch"

# IRIDIUM_RB_FOLDER=1 names the default card root (/media/sd); a missing
# folder fails cleanly instead of mounting anything.
if IRIDIUM_RB_FOLDER="$tmp/no-such-folder" ROCKBOX_BUILD=ipod6g IRIDIUM_RB_RUN="$tmp/run" "$ensure" >/dev/null 2>&1; then
    fail "folder mode accepted a missing folder"
fi

# Failures in folder mode leave no partial folder or scratch folder behind.
failfolder=$tmp/folder-fail
mkdir -p "$failfolder"
IRIDIUM_RB_FOLDER="$failfolder" ROCKBOX_BUILD=ipod6g fault=copy check 1 "" ipod6g 2>/dev/null || fail "folder mode copy failure leaked"
[ ! -e "$failfolder/.rockbox" ] || fail "failed folder install left a partial .rockbox"
[ -z "$(find "$failfolder" -maxdepth 1 -name '.rbcopy.*' -print)" ] || fail "folder mode stage leaked"

echo "test-rbensure: PASS"
