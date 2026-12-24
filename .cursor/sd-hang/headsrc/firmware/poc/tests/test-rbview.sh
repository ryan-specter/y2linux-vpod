#!/bin/sh
# test-rbview: podium-rbview gives each Rockbox build one view with the shape
# Rockbox expects, points it at that build's own folder, and never replaces a
# real directory. Runs on a temporary tree, so no drive and no root are needed.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tool=$here/../podium-rbview
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

disk=$tmp/disk
rb=$tmp/rb
mkdir -p "$disk/.rockbox/rocks" "$disk/.rockbox-podbox/rocks" "$disk/.rockbox-rockpod" \
         "$rb/podbox" "$rb/rockpod" "$rb/rockpod/.rockbox"
echo stock > "$disk/.rockbox/id"
echo podbox > "$disk/.rockbox-podbox/id"
echo rockpod > "$disk/.rockbox-rockpod/id"
echo PodBox > "$rb/podbox/label"
echo RockPod > "$rb/rockpod/label"
echo firmware > "$rb/rockbox.bin"
# rockpod already has a real directory: the view must leave it alone.
echo mine > "$rb/rockpod/.rockbox/keep"
# emptied's folder does not exist yet: it is the missing-folder case.
mkdir -p "$rb/emptied"
echo Emptied > "$rb/emptied/label"

export PODIUM_DISK=$disk PODIUM_RB=$rb

# A missing folder is reported, and no link is left pointing at nothing.
if "$tool" status >/dev/null 2>&1; then fail "status passed with a build whose folder is missing"; fi
if "$tool" up >/dev/null 2>&1; then fail "up passed with a build whose folder is missing"; fi

# The builds that do have folders got their views even so.
[ -L "$rb/podbox/.rockbox" ] || fail "podbox has no view"
[ "$(cat "$rb/podbox/.rockbox/id")" = podbox ] || fail "podbox's view is not podbox's folder"
[ "$(cat "$rb/stock/.rockbox/id")" = stock ] || fail "the stock view is not the stock folder"
[ -L "$rb/stock/rockbox.bin" ] || fail "the stock view has no firmware link"
[ "$(cat "$rb/stock/rockbox.bin")" = firmware ] || fail "the stock firmware link is broken"
if [ -e "$rb/emptied/.rockbox" ] || [ -L "$rb/emptied/.rockbox" ]; then
    fail "emptied got a view with no folder"
fi
[ -f "$rb/rockpod/.rockbox/keep" ] || fail "a real .rockbox directory was replaced"
[ ! -L "$rb/rockpod/.rockbox" ] || fail "a real .rockbox directory became a link"

# The views are links into the drive, not copies: an edit is seen by the build.
echo changed >> "$rb/podbox/.rockbox/id"
[ "$(cat "$disk/.rockbox-podbox/id")" = "podbox
changed" ] || fail "the view is not the same bytes as the build's folder"

# The stock view's firmware is a link, so a replaced binary in the builds'
# root is what the view reads.
echo next > "$rb/rockbox.bin"
[ "$(cat "$rb/stock/rockbox.bin")" = next ] || fail "the firmware link is stale"

"$tool" down >/dev/null 2>&1 || fail "down failed"
[ ! -L "$rb/podbox/.rockbox" ] || fail "down left podbox's link"
[ ! -L "$rb/stock/.rockbox" ] || fail "down left the stock link"
[ -f "$rb/rockpod/.rockbox/keep" ] || fail "down removed a real directory"

# A folder that appears later gets a view, and one that is removed behind a
# live link loses it, so tools never read an empty installation.
mkdir -p "$disk/.rockbox-emptied"
"$tool" up emptied >/dev/null 2>&1 || fail "up emptied failed while its folder exists"
[ -L "$rb/emptied/.rockbox" ] || fail "emptied has no view while its folder exists"
rm -rf "$disk/.rockbox-emptied"
if "$tool" up emptied >/dev/null 2>&1; then fail "up passed after the folder was removed"; fi
[ ! -L "$rb/emptied/.rockbox" ] || fail "a link to a removed folder survived"

# status is quiet and successful when every build has its view.
rm -rf "$rb/emptied"
"$tool" up >/dev/null 2>&1 || fail "up failed on a complete tree"
"$tool" status > /dev/null || fail "status failed on a complete tree"

echo "test-rbview: ok"
