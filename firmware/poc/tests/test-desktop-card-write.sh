#!/bin/sh
# The desktop's SD images on a y2-platform protected card: opening a write
# window, setting the owner switch for later starts, renewing the window while
# an image is written, and releasing it at unmount. Uses a fake y2-platform
# that only records the call and flips a fake /proc/mounts between ro and rw.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tool=$poc/iridium-desktop-storage
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

mkdir -p "$tmp/bin" "$tmp/sd" "$tmp/plat" "$tmp/state" "$tmp/run"
printf '/dev/mmcblk1p1 %s vfat ro,nosuid,nodev 0 0\n' "$tmp/sd" > "$tmp/mounts"
printf '#!/bin/sh\n' > "$tmp/bin/y2-platform"
printf 'printf "%%s\\n" "$*" >> "%s/calls"\n' "$tmp" >> "$tmp/bin/y2-platform"
cat >> "$tmp/bin/y2-platform" <<EOF
case "\$*" in
    *--release*) printf '/dev/mmcblk1p1 $tmp/sd vfat ro,nosuid,nodev 0 0\n' > "$tmp/mounts" ;;
    *"media write"*) printf '/dev/mmcblk1p1 $tmp/sd vfat rw,nosuid,nodev 0 0\n' > "$tmp/mounts" ;;
esac
EOF
chmod +x "$tmp/bin/y2-platform"
printf '#!/bin/sh\necho mkfs "\$@" >> "%s/mkfs-calls"\n' "$tmp" > "$tmp/bin/fake-mkfs"
chmod +x "$tmp/bin/fake-mkfs"

export IRIDIUM_SD_DIR="$tmp/sd"
export IRIDIUM_SD_ALLOW_DIR=1
export IRIDIUM_MOUNTS_FILE="$tmp/mounts"
export IRIDIUM_SD_PLATFORM_DIR="$tmp/plat"
export IRIDIUM_Y2_PLATFORM="$tmp/bin/y2-platform"
export IRIDIUM_DESKTOP_IMG="$tmp/sd/.iridium/desktop-storage.img"
export IRIDIUM_DESKTOP_RUN="$tmp/run"
export IRIDIUM_STATE="$tmp/state"
export IRIDIUM_DESKTOP_LOG="$tmp/desktop.log"
export IRIDIUM_MKFS_EXT4="$tmp/bin/fake-mkfs"

# 1. card-write sets the owner switch and opens the window on a protected card.
out=$(sh "$tool" card-write)
[ "$out" = rw ] || fail "card-write printed '$out'"
[ -f "$tmp/plat/sd-always-writable" ] || fail "owner switch not set"
grep -q 'media write --holder reborn --seconds 600' "$tmp/calls" || fail "no write window opened: $(cat "$tmp/calls")"

# 2. renew extends the same window and release closes it again.
out=$(sh "$tool" card-renew)
[ "$out" = rw ] || fail "card-renew printed '$out'"
[ "$(grep -c 'media write --holder reborn --seconds 600' "$tmp/calls")" -eq 2 ] || fail "window not renewed"
sh "$tool" card-release
grep -q 'media write --holder reborn --release' "$tmp/calls" || fail "window not released"
grep -q " $tmp/sd vfat ro" "$tmp/mounts" || fail "card not read-only after release"

# 3. ensure-image works on a card that starts read-only: it opens a window,
# writes the image and flips it into place.
export IRIDIUM_DESKTOP_IMG_MB=256
rm -f "$tmp/calls"
sh "$tool" ensure-image || fail "ensure-image failed on protected card"
[ -f "$IRIDIUM_DESKTOP_IMG" ] || fail "desktop image was not created"
[ "$(wc -c < "$IRIDIUM_DESKTOP_IMG" | tr -d ' ')" -ge 268435456 ] || fail "desktop image too small"
[ -f "$tmp/mkfs-calls" ] || fail "mkfs was not called"
grep -q 'media write --holder reborn --seconds 600' "$tmp/calls" || fail "ensure-image did not open a write window"

# 4. A card that cannot be made writable falls back without creating a lock file.
printf '/dev/mmcblk1p1 %s vfat ro,nosuid,nodev 0 0\n' "$tmp/sd" > "$tmp/mounts"
printf '#!/bin/sh\nexit 1\n' > "$tmp/bin/y2-platform"
chmod +x "$tmp/bin/y2-platform"
export IRIDIUM_DESKTOP_IMG="$tmp/sd/.iridium/other.img"
if sh "$tool" card-write >/dev/null 2>&1; then fail "card-write succeeded without a window"; fi
if sh "$tool" ensure-image >/dev/null 2>&1; then fail "ensure-image succeeded without a writable card"; fi
[ ! -e "$tmp/sd/.iridium/other.img" ] || fail "partial image left behind"

echo "test-desktop-card-write: ok"
