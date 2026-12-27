#!/bin/sh
# Test iridium-rbupdate: a build download updates /data/podium/rb/<id>/rockbox.bin
# and its internal .rockbox template, and installs the single visible .rockbox
# folder on the card. --from-disk restores or switches .rockbox from the
# internal template, without a download.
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
grep -q "@progress 100" "$tmp/out" || { cat "$tmp/out"; fail "no completion progress"; }
[ "$(cat "$tmp/rb/ipod6g/rockbox.bin")" = "PAYLOAD-RB6G" ] || fail "rockbox.bin header not stripped"
[ -s "$tmp/rb/ipod6g/.rockbox/rockbox.ipod" ] || fail "internal template was not updated"
[ -s "$tmp/mnt/.rockbox/rockbox.ipod" ] || fail ".rockbox not copied to the card"
[ -s "$tmp/mnt/.rockbox/config.cfg" ] || fail "config.cfg not copied"
[ ! -e "$tmp/mnt/.rockbox-ipod6g" ] || fail "a visible .rockbox-ipod6g folder was made"
[ ! -e "$tmp/rb/rockbox.bin" ] || fail "6G build touched the stock root"

# --from-disk restores .rockbox without a download, leaves card media alone,
# and removes a legacy per-build folder.
mkdir -p "$tmp/rb/ipod6g/.rockbox/rocks" "$tmp/mnt2/.rockbox-old"
printf 'rocks\n' > "$tmp/rb/ipod6g/.rockbox/rocks/apps.txt"
printf 'keep\n' > "$tmp/mnt2/keep.txt"
printf 'old\n' > "$tmp/mnt2/.rockbox-old/stale"
printf 'song\n' > "$tmp/mnt2/Music.mp3"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt2" \
IRIDIUM_FETCH=/bin/false sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out2" 2>&1 ||
    { cat "$tmp/out2"; fail "rbupdate --from-disk failed"; }
grep -q "@progress 30 Copying Rockbox files" "$tmp/out2" ||
    { cat "$tmp/out2"; fail "no copy progress line"; }
grep -q "restored ipod6g" "$tmp/out2" ||
    { cat "$tmp/out2"; fail "no restored ipod6g line"; }
[ -s "$tmp/mnt2/.rockbox/rockbox.ipod" ] || fail "--from-disk did not restore rockbox.ipod"
[ -s "$tmp/mnt2/.rockbox/rocks/apps.txt" ] || fail "--from-disk did not restore subfolders"
[ ! -e "$tmp/mnt2/.rockbox-old" ] || fail "--from-disk left a legacy .rockbox-* folder"
[ "$(cat "$tmp/mnt2/keep.txt")" = keep ] || fail "--from-disk changed another card file"
[ "$(cat "$tmp/mnt2/Music.mp3")" = song ] || fail "--from-disk changed media"
[ -z "$(find "$tmp/mnt2" -maxdepth 1 -name '.rbcopy-*' -print)" ] || fail "temporary copy left on card"

# Asking to restore the build already in .rockbox does not overwrite it
# (the owner's settings there are kept).
printf 'mine\n' > "$tmp/mnt2/.rockbox/user.cfg"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt2" \
IRIDIUM_FETCH=/bin/false sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out3" 2>&1 &&
    fail "--from-disk overwrote an existing .rockbox"
grep -q "already has this build on the vPod drive" "$tmp/out3" ||
    { cat "$tmp/out3"; fail "no already-present error"; }
[ "$(cat "$tmp/mnt2/.rockbox/user.cfg")" = mine ] || fail "refused restore changed settings"

# A .rockbox holding another build, or a half-copied one, is replaced from
# the template; music and other files stay, and no backup or staging folder
# is left behind.
mkdir -p "$tmp/mnt5/.rockbox/rocks" "$tmp/mnt5/Music"
printf 'half\n' > "$tmp/mnt5/.rockbox/rocks/half.rock"
printf 'song\n' > "$tmp/mnt5/Music/song.mp3"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt5" \
IRIDIUM_FETCH=/bin/false sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out5" 2>&1 ||
    { cat "$tmp/out5"; fail "--from-disk did not replace a half-copied .rockbox"; }
[ -s "$tmp/mnt5/.rockbox/rockbox.ipod" ] || fail "the replaced .rockbox has no rockbox.ipod"
[ ! -e "$tmp/mnt5/.rockbox/rocks/half.rock" ] || fail "the half-copied files stayed"
[ "$(cat "$tmp/mnt5/Music/song.mp3")" = song ] || fail "replacing .rockbox touched the music"
[ -z "$(find "$tmp/mnt5" -maxdepth 1 \( -name '*.bak.*' -o -name '.rbcopy-*' \) -print)" ] ||
    fail "replacing .rockbox left a backup or staging folder"

# PodBox and RockPod: each fork updates its own template and the same visible
# .rockbox, prints progress with its name, and uses its staged URL file.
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
[ "$(cat "$tmp/rb2/podbox/rockbox.bin")" = "PAYLOAD-PODBOX" ] ||
    fail "podbox rockbox.bin header not stripped"
[ -s "$tmp/rb2/podbox/.rockbox/rockbox.ipod" ] || fail "podbox template was not updated"
[ -s "$tmp/mnt-pb/.rockbox/rockbox.ipod" ] || fail "podbox did not install .rockbox"
[ ! -e "$tmp/mnt-pb/.rockbox-podbox" ] || fail "podbox made a visible .rockbox-podbox"
[ ! -e "$tmp/rb2/podbox/url" ] || fail "podbox test unexpectedly wrote a url file"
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
[ -s "$tmp/mnt-rp/.rockbox/rockbox.ipod" ] || fail "rockpod did not install .rockbox"
[ ! -e "$tmp/mnt-rp/.rockbox-rockpod" ] || fail "rockpod made a visible .rockbox-rockpod"

for want in \
    'https://download.rockbox.org/release/4.0/rockbox-ipod6g-4.0.zip' \
    'https://github.com/anthonyfletcher/podbox/releases/latest/download/rockbox-ipod6g.zip' \
    'https://github.com/nuxcodes/rockpod/releases/latest/download/rockbox-ipod6g.zip'; do
    grep -Fq "$want" "$here/../iridium-rbupdate" || fail "missing update source $want"
done

# A failed download names a cause and does not replace the packaged build.
printf 'PACKAGED\n' > "$tmp/rb/ipod6g/rockbox.bin"
printf 'PACKAGED\n' > "$tmp/rb/ipod6g/.rockbox/rockbox.ipod"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt" IRIDIUM_FETCH=/bin/false \
IRIDIUM_RB_URL="https://example.invalid/rockbox.zip" \
sh "$here/../iridium-rbupdate" ipod6g > "$tmp/off" 2>&1 &&
    fail "offline rbupdate succeeded"
grep -q "Check your Wi-Fi" "$tmp/off" && fail "generic Wi-Fi download error: $(cat "$tmp/off")"
grep -Eq "Wi-Fi is not connected|cannot reach the internet|download failed" "$tmp/off" ||
    fail "offline rbupdate did not name the cause: $(cat "$tmp/off")"
[ "$(cat "$tmp/rb/ipod6g/rockbox.bin")" = "PACKAGED" ] || fail "failed download replaced rockbox.bin"
[ "$(cat "$tmp/rb/ipod6g/.rockbox/rockbox.ipod")" = "PACKAGED" ] || fail "failed download replaced template"

# Another fork must not restore the stock build's visible .rockbox when its
# own template is missing.
mkdir -p "$tmp/rb3/podbox" "$tmp/disk3/.rockbox" "$tmp/mnt3/.rockbox"
printf 'STOCK\n' > "$tmp/disk3/.rockbox/rockbox.ipod"
printf 'STOCK\n' > "$tmp/mnt3/.rockbox/rockbox.ipod"
if IRIDIUM_RB_DIR="$tmp/rb3" IRIDIUM_RB_DISK="$tmp/disk3" IRIDIUM_RB_MOUNT="$tmp/mnt3" \
   sh "$here/../iridium-rbupdate" podbox --from-disk > "$tmp/out-pb-missing" 2>&1; then
    fail "--from-disk podbox restored the stock .rockbox"
fi
grep -q 'no .rockbox template' "$tmp/out-pb-missing" ||
    { cat "$tmp/out-pb-missing"; fail "unexpected --from-disk podbox error"; }
[ "$(cat "$tmp/mnt3/.rockbox/rockbox.ipod")" = STOCK ] ||
    fail "--from-disk podbox changed the stock .rockbox"
echo "test-rbupdate-ipod6g: PASS"
