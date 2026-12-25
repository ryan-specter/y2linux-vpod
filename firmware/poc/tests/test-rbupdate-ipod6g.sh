#!/bin/sh
# test-rbupdate-ipod6g: iridium-rbupdate ipod6g writes rb/ipod6g/rockbox.bin
# and .rockbox-ipod6g on the drive from a zip archive, and restores
# .rockbox-ipod6g offline from /data/podium/disk with --from-disk.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

python3 - "$tmp/rb.zip" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w") as z:
    z.writestr(".rockbox/rockbox.ipod", b"\x01\x02\x03\x04\x05\x06\x07\x08PAYLOAD-RB6G")
    z.writestr(".rockbox/config.cfg", "volume: 0\n")
PY
mkdir -p "$tmp/rb" "$tmp/mnt"
IRIDIUM_RB_URL="file://$tmp/rb.zip" IRIDIUM_RB_DIR="$tmp/rb" \
IRIDIUM_RB_MOUNT="$tmp/mnt" IRIDIUM_FETCH="$here/../iridium-fetch" sh "$here/../iridium-rbupdate" ipod6g > "$tmp/out" 2>&1 ||
    { cat "$tmp/out"; fail "rbupdate ipod6g failed"; }
grep -q "updated ipod6g" "$tmp/out" || { cat "$tmp/out"; fail "no updated ipod6g line"; }
[ "$(cat "$tmp/rb/ipod6g/rockbox.bin")" = "PAYLOAD-RB6G" ] || fail "rockbox.bin header not stripped"
[ -s "$tmp/mnt/.rockbox-ipod6g/rockbox.ipod" ] || fail ".rockbox-ipod6g not copied"
[ -s "$tmp/mnt/.rockbox-ipod6g/config.cfg" ] || fail "config.cfg not copied"
[ -s "$tmp/mnt/.rockbox/rockbox.ipod" ] || fail "stock .rockbox not mirrored"
[ -s "$tmp/mnt/.rockbox/config.cfg" ] || fail "stock .rockbox is incomplete"
[ ! -e "$tmp/rb/rockbox.bin" ] || fail "6G build touched default folder"

# --from-disk restores the folder without a download and leaves the card's
# other files alone; an existing folder is never overwritten.
mkdir -p "$tmp/disk/.rockbox-ipod6g/rocks" "$tmp/mnt2"
cp -a "$tmp/mnt/.rockbox-ipod6g/." "$tmp/disk/.rockbox-ipod6g/"
printf 'rocks\n' > "$tmp/disk/.rockbox-ipod6g/rocks/apps.txt"
printf 'keep\n' > "$tmp/mnt2/keep.txt"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt2" \
IRIDIUM_RB_SOURCE="$tmp/disk/.rockbox-ipod6g" IRIDIUM_FETCH=/bin/false \
sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out2" 2>&1 ||
    { cat "$tmp/out2"; fail "rbupdate --from-disk failed"; }
grep -q "@progress 30 Copying Rockbox files" "$tmp/out2" ||
    { cat "$tmp/out2"; fail "no copy progress line"; }
grep -q "restored ipod6g" "$tmp/out2" ||
    { cat "$tmp/out2"; fail "no restored ipod6g line"; }
[ -s "$tmp/mnt2/.rockbox-ipod6g/rockbox.ipod" ] || fail "--from-disk did not restore rockbox.ipod"
[ -s "$tmp/mnt2/.rockbox-ipod6g/rocks/apps.txt" ] || fail "--from-disk did not restore subfolders"
[ -s "$tmp/mnt2/.rockbox/rockbox.ipod" ] || fail "--from-disk did not create stock .rockbox"
[ "$(cat "$tmp/mnt2/keep.txt")" = keep ] || fail "--from-disk changed another card file"
[ -z "$(find "$tmp/mnt2" -maxdepth 1 -name '.rbcopy-*' -print)" ] || fail "temporary copy left on card"

# A card that already has the fork folder but no stock .rockbox (the first
# boot after flashing) is repaired without overwriting the fork folder.
mkdir -p "$tmp/mnt4/.rockbox-ipod6g"
cp -a "$tmp/disk/.rockbox-ipod6g/." "$tmp/mnt4/.rockbox-ipod6g/"
printf 'existing\n' > "$tmp/mnt4/.rockbox-ipod6g/user.cfg"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt4" \
IRIDIUM_RB_SOURCE="$tmp/disk/.rockbox-ipod6g" IRIDIUM_FETCH=/bin/false \
sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out4" 2>&1 ||
    { cat "$tmp/out4"; fail "rbupdate --from-disk did not repair missing .rockbox"; }
grep -q "restored ipod6g" "$tmp/out4" || { cat "$tmp/out4"; fail "no restored line for repair"; }
[ -s "$tmp/mnt4/.rockbox/rockbox.ipod" ] || fail "repair did not create stock .rockbox"
[ "$(cat "$tmp/mnt4/.rockbox-ipod6g/user.cfg")" = existing ] ||
    fail "repair overwrote the fork folder"
[ -z "$(find "$tmp/mnt4" -maxdepth 1 -name '.rbstock-*' -print)" ] || fail "repair left a temporary stock folder"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt2" \
IRIDIUM_RB_SOURCE="$tmp/disk/.rockbox-ipod6g" IRIDIUM_FETCH=/bin/false \
sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out3" 2>&1 &&
    fail "--from-disk overwrote an existing folder"
grep -q "already on the vPod drive" "$tmp/out3" ||
    { cat "$tmp/out3"; fail "no already-present error"; }

# A folder without rockbox.ipod is what a half-finished copy leaves. It is
# replaced by the complete internal copy; music and other files stay, and no
# backup or staging folder is left behind.
mkdir -p "$tmp/mnt5/.rockbox-ipod6g/rocks" "$tmp/mnt5/Music"
printf 'half\n' > "$tmp/mnt5/.rockbox-ipod6g/rocks/half.rock"
printf 'song\n' > "$tmp/mnt5/Music/song.mp3"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt5" \
IRIDIUM_RB_SOURCE="$tmp/disk/.rockbox-ipod6g" IRIDIUM_FETCH=/bin/false \
sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out5" 2>&1 ||
    { cat "$tmp/out5"; fail "--from-disk did not replace a half-copied folder"; }
[ -s "$tmp/mnt5/.rockbox-ipod6g/rockbox.ipod" ] || fail "the half-copied folder has no rockbox.ipod"
[ ! -e "$tmp/mnt5/.rockbox-ipod6g/rocks/half.rock" ] || fail "the half-copied files stayed"
[ "$(cat "$tmp/mnt5/Music/song.mp3")" = song ] || fail "replacing the folder touched the music"
[ -z "$(find "$tmp/mnt5" -maxdepth 1 \( -name '*.bak.*' -o -name '.rbcopy-*' \) -print)" ] ||
    fail "replacing the folder left a backup or staging folder"

# PodBox and RockPod: each fork updates into its own folder and drive folder,
# prints download progress with its name, and can use the URL staged by the
# package when no --url/IRIDIUM_RB_URL is given.
python3 - "$tmp/podbox.zip" "$tmp/rockpod.zip" <<'PY'
import sys, zipfile
for path, tag in zip(sys.argv[1:], (b"PAYLOAD-PODBOX", b"PAYLOAD-ROCKPOD")):
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(".rockbox/rockbox.ipod", b"\1\2\3\4ip6g" + tag)
        z.writestr(".rockbox/config.cfg", "volume: 0\n")
PY
mkdir -p "$tmp/rb2/podbox" "$tmp/rb2/rockpod" "$tmp/mnt-pb" "$tmp/mnt-rp"
printf 'PodBox\nRockbox fork\n' > "$tmp/rb2/podbox/label"
IRIDIUM_RB_URL="file://$tmp/podbox.zip" IRIDIUM_RB_DIR="$tmp/rb2" \
IRIDIUM_RB_MOUNT="$tmp/mnt-pb" IRIDIUM_FETCH="$here/../iridium-fetch" \
sh "$here/../iridium-rbupdate" podbox > "$tmp/pb-out" 2>&1 ||
    { cat "$tmp/pb-out"; fail "rbupdate podbox failed"; }
grep -q "updated podbox" "$tmp/pb-out" || { cat "$tmp/pb-out"; fail "no updated podbox line"; }
grep -q "@download .*PodBox" "$tmp/pb-out" ||
    { cat "$tmp/pb-out"; fail "no PodBox download progress"; }
grep -q "@progress 100" "$tmp/pb-out" ||
    { cat "$tmp/pb-out"; fail "no completion progress"; }
[ "$(cat "$tmp/rb2/podbox/rockbox.bin")" = "PAYLOAD-PODBOX" ] ||
    fail "podbox rockbox.bin header not stripped"
[ -s "$tmp/mnt-pb/.rockbox-podbox/rockbox.ipod" ] || fail ".rockbox-podbox not copied"
[ -s "$tmp/mnt-pb/.rockbox/rockbox.ipod" ] || fail "podbox did not mirror stock .rockbox"
[ ! -e "$tmp/mnt-pb/.rockbox-ipod6g" ] || fail "podbox touched .rockbox-ipod6g"
printf 'file://%s\n' "$tmp/rockpod.zip" > "$tmp/rb2/rockpod/url"
IRIDIUM_RB_DIR="$tmp/rb2" IRIDIUM_RB_MOUNT="$tmp/mnt-rp" \
IRIDIUM_FETCH="$here/../iridium-fetch" \
sh "$here/../iridium-rbupdate" rockpod > "$tmp/rp-out" 2>&1 ||
    { cat "$tmp/rp-out"; fail "rbupdate rockpod failed"; }
grep -q "updated rockpod" "$tmp/rp-out" || { cat "$tmp/rp-out"; fail "no updated rockpod line"; }
grep -q "@download .*RockPod" "$tmp/rp-out" ||
    { cat "$tmp/rp-out"; fail "no RockPod download progress"; }
[ "$(cat "$tmp/rb2/rockpod/rockbox.bin")" = "PAYLOAD-ROCKPOD" ] ||
    fail "rockpod rockbox.bin header not stripped"
[ -s "$tmp/mnt-rp/.rockbox-rockpod/rockbox.ipod" ] || fail ".rockbox-rockpod not copied"
[ -s "$tmp/mnt-rp/.rockbox/rockbox.ipod" ] || fail "rockpod did not mirror stock .rockbox"

# The published update sources: Rockbox 6G from the Rockbox 4.0 release, the
# forks from their own latest GitHub releases.
for want in \
    'https://download.rockbox.org/release/4.0/rockbox-ipod6g-4.0.zip' \
    'https://github.com/anthonyfletcher/podbox/releases/latest/download/rockbox-ipod6g.zip' \
    'https://github.com/nuxcodes/rockpod/releases/latest/download/rockbox-ipod6g.zip'; do
    grep -Fq "$want" "$here/../iridium-rbupdate" || fail "missing update source $want"
done

# A failed download names a cause and does not replace the packaged build.
printf 'PACKAGED\n' > "$tmp/rb/ipod6g/rockbox.bin"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt" IRIDIUM_FETCH=/bin/false \
IRIDIUM_RB_URL="https://example.invalid/rockbox.zip" \
sh "$here/../iridium-rbupdate" ipod6g > "$tmp/off" 2>&1 &&
    fail "offline rbupdate succeeded"
grep -q "Check your Wi-Fi" "$tmp/off" && fail "generic Wi-Fi download error: $(cat "$tmp/off")"
grep -Eq "Wi-Fi is not connected|cannot reach the internet|download failed" "$tmp/off" ||
    fail "offline rbupdate did not name the cause: $(cat "$tmp/off")"
[ "$(cat "$tmp/rb/ipod6g/rockbox.bin")" = "PACKAGED" ] || fail "failed download replaced rockbox.bin"
mkdir -p "$tmp/mnt3"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt3" \
IRIDIUM_RB_SOURCE="$tmp/disk/.rockbox-ipod6g" IRIDIUM_FETCH=/bin/false \
sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/seed" 2>&1 ||
    { cat "$tmp/seed"; fail "from-disk after a failed download"; }
echo "rbupdate ipod6g tests passed"
