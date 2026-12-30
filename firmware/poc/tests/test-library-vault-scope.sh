#!/bin/sh
# test-library-vault-scope: the hidden .iridium-originals vault holds copies
# only of what the player itself put on the card (YouTube Music downloads in
# Music/YTMusic/ and files dropped into Import, moved to Music/Imported/).
# Music copied from a computer -- a Rockbox library in /Music, Audiobooks,
# iTunes/Finder-synced files in iPod_Control/Music -- stays in one place, and
# duplicate copies older builds kept for those paths are removed.
#
# Usage: sh firmware/poc/tests/test-library-vault-scope.sh
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac

here=$(cd "$(dirname "$0")" && pwd)
src="$here/../podium-library.c"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

cc $arm_flags -D_FILE_OFFSET_BITS=64 -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/podium-library" "$src" || fail "build failed"

python3 - "$tmp/disk" <<'PY'
import math, os, struct, sys, wave
root = sys.argv[1]
def wav(path, hz):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
        w.writeframes(b"".join(struct.pack("<h", int(5000 * math.sin(2 * math.pi * hz * i / 44100)))
                               for i in range(44100)))
# A Rockbox user's library: plain files in /Music, one in a subfolder.
wav(os.path.join(root, "Music", "Rockbox Song.wav"), 330)
wav(os.path.join(root, "Music", "Album", "Sub Song.wav"), 370)
wav(os.path.join(root, "Audiobooks", "Book.wav"), 410)
# Files the player added: a file dropped into Import, a YouTube Music download.
wav(os.path.join(root, "Music", "Imported", "Dropped.wav"), 470)
wav(os.path.join(root, "Music", "YTMusic", "Downloaded.wav"), 520)
# A track synced from a computer by iTunes/Finder.
wav(os.path.join(root, "iPod_Control", "Music", "F00", "Synced.wav"), 610)
PY

disk="$tmp/disk"
vault="$disk/.iridium-originals"
manifest="$tmp/manifest"
run_lib() {
    "$tmp/podium-library" --in-place --views "$tmp/views" "$disk" "$manifest" \
        "$disk/Music" "$disk/Audiobooks" "$disk/iPod_Control/Music"
}
vault_files() {
    find "$vault" -type f 2>/dev/null | sed "s|$vault/||" | sort
}

# 1. First build: only Music/YTMusic and Music/Imported get hidden copies.
mkdir -p "$tmp/views"
run_lib > "$tmp/out1.txt" || fail "first build failed"
[ "$(vault_files)" = "$(printf '%s\n' 'Music/Imported/Dropped.wav' 'Music/YTMusic/Downloaded.wav' 'db.stamp' | sort)" ] \
    || fail "unexpected vault contents: $(vault_files)"
for keep in "Music/Rockbox Song.wav" "Music/Album/Sub Song.wav" "Audiobooks/Book.wav" \
            "Music/Imported/Dropped.wav" "Music/YTMusic/Downloaded.wav"; do
    [ -f "$disk/$keep" ] || fail "working copy $keep missing after first build"
done
[ -f "$disk/iPod_Control/Music/F00/Synced.wav" ] || fail "synced track went away"
grep -q "6 tracks" "$tmp/out1.txt" || fail "first build did not list six tracks: $(cat "$tmp/out1.txt")"

# 2. Duplicates an older build kept for computer-added songs are removed on the
#    next pass; their working copies, and the device-added vault copies, stay.
mkdir -p "$vault/Music/Album" "$vault/Audiobooks"
cp "$disk/Music/Rockbox Song.wav" "$vault/Music/Rockbox Song.wav"
cp "$disk/Music/Album/Sub Song.wav" "$vault/Music/Album/Sub Song.wav"
cp "$disk/Audiobooks/Book.wav" "$vault/Audiobooks/Book.wav"
rm -f "$manifest.sig"
run_lib > "$tmp/out2.txt" || fail "legacy cleanup run failed"
[ "$(vault_files)" = "$(printf '%s\n' 'Music/Imported/Dropped.wav' 'Music/YTMusic/Downloaded.wav' 'db.stamp' | sort)" ] \
    || fail "legacy duplicates survived: $(vault_files)"
[ ! -e "$vault/Audiobooks" ] || fail "empty Audiobooks vault folder was left behind"
[ ! -e "$vault/Music/Album" ] || fail "empty album vault folder was left behind"
[ -f "$disk/Music/Rockbox Song.wav" ] || fail "cleanup removed the Rockbox working copy"
[ -f "$disk/Audiobooks/Book.wav" ] || fail "cleanup removed the audiobook working copy"
[ -f "$disk/Music/Album/Sub Song.wav" ] || fail "cleanup removed the subfolder working copy"

# 3. A card with no device-added songs gets no .iridium-originals at all, even
#    when an older build left copies there.
rm -rf "$disk/Music/YTMusic" "$disk/Music/Imported"
mkdir -p "$vault/Music" "$vault/Audiobooks"
cp "$disk/Music/Rockbox Song.wav" "$vault/Music/Rockbox Song.wav"
cp "$disk/Audiobooks/Book.wav" "$vault/Audiobooks/Book.wav"
rm -f "$manifest.sig"
run_lib > "$tmp/out3.txt" || fail "legacy-only card run failed"
[ ! -e "$vault" ] || fail ".iridium-originals remained with only computer-added songs: $(ls -A "$vault")"
for keep in "Music/Rockbox Song.wav" "Music/Album/Sub Song.wav" "Audiobooks/Book.wav"; do
    [ -f "$disk/$keep" ] || fail "working copy $keep lost in legacy-only cleanup"
done
grep -q "4 tracks" "$tmp/out3.txt" || fail "legacy-only card did not list four tracks: $(cat "$tmp/out3.txt")"
[ "$(grep -c 'Rockbox Song' "$manifest" || :)" = 1 ] || fail "Rockbox Song listed more than once: $(cat "$manifest")"

# 4. Owner deleted a working copy that an older build had also vaulted (iTunesDB
#    unchanged since db.stamp): the hidden copy goes, the song leaves the
#    library, and no .iridium-originals stays behind.
mkdir -p "$vault/Music"
cp "$disk/Music/Rockbox Song.wav" "$vault/Music/Rockbox Song.wav"
python3 - "$disk/iPod_Control/iTunes/iTunesDB" "$vault/db.stamp" <<'PY'
import hashlib, os, sys
b = open(sys.argv[1], "rb").read()
with open(sys.argv[2], "w") as f:
    f.write("%d %s\n" % (len(b), hashlib.sha1(b).hexdigest()))
    f.write("Music/Rockbox Song.wav\n")
PY
rm -f "$disk/Music/Rockbox Song.wav" "$manifest.sig"
run_lib > "$tmp/out4.txt" || fail "deleted legacy song run failed"
[ ! -e "$vault" ] || fail ".iridium-originals remained after its last song was deleted"
[ ! -e "$disk/Music/Rockbox Song.wav" ] || fail "deleted Rockbox song was restored"
! grep -q 'Rockbox Song' "$manifest" || fail "deleted Rockbox song is still in the library: $(cat "$manifest")"
grep -q "3 tracks" "$tmp/out4.txt" || fail "deleted song run did not list three tracks: $(cat "$tmp/out4.txt")"

echo "test-library-vault-scope: ok"
