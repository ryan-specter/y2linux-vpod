#!/bin/sh
# What a guest left open on the card must not keep the next one off it.
#
# While a guest runs, its front end keeps the drive open read-only for films and a
# library job looks at it. When both have ended (or were killed), iridium-vpod has
# to close those views before it judges who owns the card. As long as the front end
# or the guest lives, they stay.
#
# Runs as root on Linux with loop devices and mkfs.vfat; skips elsewhere.
#
# Usage: sh firmware/poc/tests/test-vpod-views.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }
[ "$(uname -s)" = Linux ] && [ "$(id -u)" = 0 ] && [ -e /dev/loop-control ] &&
    command -v mkfs.vfat >/dev/null || { echo "test-vpod-views: skip (needs root, loop devices, mkfs.vfat)"; exit 0; }

tmp=$(mktemp -d)
open() { awk -v d="$1" '$2 == d { found = 1 } END { exit !found }' /proc/mounts; }
cleanup() {
    for d in "$tmp/films" "$tmp/mnt" "$tmp/share" "$look"; do
        ! open "$d" || umount -l "$d"
    done
    losetup -d "$card" 2>/dev/null || :
    rm -rf "$tmp" "$look"
}
look=/run/iridium/look.test$$
card=
trap cleanup EXIT

mkdir -p "$tmp/bin" "$tmp/films" "$tmp/mnt" "$tmp/share" "$look" /data/podium/logs
cat > "$tmp/bin/pidof" <<'EOF'
#!/bin/sh
for p in "$@"; do [ ! -f "$ALIVE.$p" ] || { echo 11; exit 0; }; done
exit 1
EOF
chmod +x "$tmp/bin/pidof"
truncate -s 64M "$tmp/card.img"
mkfs.vfat -F 32 "$tmp/card.img" >/dev/null
card=$(losetup -f --show "$tmp/card.img")

vpod() {
    PATH="$tmp/bin:$PATH" ALIVE="$tmp/alive" IRIDIUM_VPOD_DEV="$card" IRIDIUM_VPOD_FILMS="$tmp/films" \
        IRIDIUM_VPOD_SHARE="$tmp/share" PODIUM_STATE_FILE="$tmp/usb.disk" sh "$here/../iridium-vpod" "$@"
}
views() {
    open "$tmp/films" || mount -t vfat -o ro,loop "$card" "$tmp/films"
    open "$look" || mount -t vfat -o ro,loop "$card" "$look"
}

# The guest lives: nothing is closed, nothing else may write.
views
: > "$tmp/alive.runner-y2"
! vpod mount "$tmp/mnt" rw 2>/dev/null || fail "the card was opened for writing under a running guest"
open "$tmp/films" && open "$look" || fail "a running guest lost its views"
rm "$tmp/alive.runner-y2"

# The front end is starting a guest: its film folder stays, an old look goes.
: > "$tmp/alive.podium-emulator"
! vpod mount "$tmp/mnt" rw 2>/dev/null || fail "the card was opened for writing while a guest starts"
open "$tmp/films" || fail "a starting guest lost its film folder"
! open "$look" || fail "a look of an ended guest was kept"
rm "$tmp/alive.podium-emulator"

# Both have ended: Linux may write, and the next guest gets the card.
mkdir -p "$look"
views
vpod mount "$tmp/mnt" rw || fail "a leftover view kept Linux off the card"
echo hello > "$tmp/mnt/hello" || fail "the card is read-only"
vpod umount "$tmp/mnt"
! open "$tmp/films" && ! open "$look" || fail "a leftover view is still open"
vpod share || fail "the card was not shared"
: > "$tmp/alive.podium-emulator"
vpod unshare || fail "the next guest was refused"
! open "$tmp/share" || fail "the share is still open"

echo "test-vpod-views: ok"
