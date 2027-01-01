#!/bin/sh
# test-drive-safety.sh: preparing a folder drive that already holds files keeps
# them. Covers media names, foreign libraries, extensions and the firmware body.
# Builds its own podium-library and boots no guest.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d /tmp/vpod-safety-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
same() { [ "$(cat "$1")" = "$2" ] || fail "$1 changed or is gone"; }

mkdir -p "$tmp/ctl/.build" "$tmp/data"
cp "$here/vpod-drive-ctl" "$here/excluded-extensions.txt" "$tmp/ctl/"
cc -O1 -o "$tmp/ctl/.build/podium-library" "$root/firmware/poc/podium-library.c" -lm
export VPOD_ROOT="$root" VPOD_DATA_DIR="$tmp/data"
ctl() { python3 "$tmp/ctl/vpod-drive-ctl" "$@" >/dev/null 2>"$tmp/err" || fail "$*: $(cat "$tmp/err")"; }

d="$tmp/drive"
r="$d/Reprise"
mkdir -p "$r/Extensions" "$r/Extensions.removed" "$r/Firmware" "$r/Apps/get-more" "$d/Import" "$d/iPod_Control/Music"
echo one > "$r/Extensions.removed/wifi.rvx"
echo two > "$r/Extensions/wifi.rvx"
echo mine > "$r/Extensions/equalizer.rvx"
echo body > "$r/Firmware/reprise.bin"
echo app > "$r/Apps/get-more/Manifest.plist"
python3 - "$d/iPod_Control/Music/LOUD.WAV" <<'PY'
import sys, wave
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(8000)
    w.writeframes(b"\0\1" * 8000)
PY

ctl prepare-guest reprise "$d"
ctl prepare-guest reprise "$d"
same "$r/Extensions.removed/wifi.rvx" one
same "$r/Extensions.removed/wifi.rvx.1" two
same "$r/Extensions/equalizer.rvx" mine
same "$d/.vpod/backup/reprise.bin" body
same "$r/Apps.removed/get-more/Manifest.plist" app
[ ! -e "$r/Apps/get-more" ] || fail "the excluded app row stayed"
[ "$(ls "$d/iPod_Control/Music")" = LOUD.WAV ] || fail "a media file was renamed"
db="$d/iPod_Control/iTunes/iTunesDB"
python3 -c 'import sys; sys.exit("LOUD.wav".encode("utf-16le") not in open(sys.argv[1], "rb").read())' "$db" ||
    fail "the track is not listed with a lower-case ending"

# Our own library takes new files.
cp "$d/iPod_Control/Music/LOUD.WAV" "$d/Import/next.wav"
ctl unmount "$d"
[ -f "$d/iPod_Control/Music/next.wav" ] || fail "an imported file did not join the library"
[ -s "$d/.vpod/iTunesDB.before" ] || fail "no copy of the library found first"

# A library with tracks elsewhere, and one from another tool, stay as they are.
cp "$db" "$tmp/own.db"
cp "$d/iPod_Control/Music/next.wav" "$d/Import/later.wav"
for how in elsewhere foreign; do
    python3 - "$tmp/own.db" "$db" "$how" <<'PY'
import sys
b = bytearray(open(sys.argv[1], "rb").read())
if sys.argv[3] == "foreign":
    b[0x18] ^= 1
else:
    b = b.replace(":iPod_Control:".encode("utf-16le"), ":Some_Folder_:".encode("utf-16le"))
open(sys.argv[2], "wb").write(b)
PY
    cp "$db" "$tmp/was.db"
    ctl prepare-guest reprise "$d"
    cmp -s "$db" "$tmp/was.db" || fail "the $how library was rewritten"
    [ -f "$d/Import/later.wav" ] || fail "an import moved beside the $how library"
done

# Beside a running guest the drive is only read.
echo three > "$r/Extensions/wifi.rvx"
ctl beside "$d" "$tmp/out"
same "$r/Extensions/wifi.rvx" three

# A user-chosen location gets a marked vPod store. Foreign files keep their
# bytes, and a song beside the store joins the library where it lies.
loc="$tmp/chosen location"
mkdir -p "$loc/Album"
echo keeper > "$loc/notes.txt"
cp "$d/iPod_Control/Music/LOUD.WAV" "$loc/Album/First.wav"
loc_before=$(cd "$loc" && find . ! -path './.vpod-store*' ! -path . | sort && cksum notes.txt Album/First.wav)
store_drive="$loc/.vpod-store/drive"
VPOD_DRIVE_MODE=folder ctl init "$store_drive"
grep -qx 'vpod-store 1' "$loc/.vpod-store/vpod-owned" || fail "no store marker"
[ -d "$store_drive/iPod_Control" ] || fail "store drive missing"
# A symlink inside the drive must not let indexing or writeback escape.
mkdir -p "$tmp/outside"
echo secret > "$tmp/outside/secret.wav"
ln -s "$tmp/outside" "$store_drive/Linked"
VPOD_DRIVE_MODE=folder ctl unmount "$store_drive"
same "$tmp/outside/secret.wav" secret
grep -q '^Album/First.wav' "$loc/.vpod-store/library.manifest" || fail "song beside store not listed"
python3 -c 'import sys; sys.exit("Album:First.wav".encode("utf-16le") not in open(sys.argv[1], "rb").read())' "$store_drive/iPod_Control/iTunes/iTunesDB" ||
    fail "song beside store not in iTunesDB"
loc_after=$(cd "$loc" && find . ! -path './.vpod-store*' ! -path . | sort && cksum notes.txt Album/First.wav)
[ "$loc_before" = "$loc_after" ] || fail "the store changed a foreign file"

# New root layout: the selected folder itself is the drive, metadata in
# .vpod-store; media in it joins the library where it lies.
loc_root="$tmp/root location"
mkdir -p "$loc_root/Album"
echo keep > "$loc_root/notes.txt"
cp "$d/iPod_Control/Music/LOUD.WAV" "$loc_root/Album/Root.wav"
VPOD_DRIVE_MODE=folder ctl init --location "$loc_root"
[ -d "$loc_root/.vpod-store" ] || fail "root store missing"
[ ! -e "$loc_root/.vpod-store/drive" ] || fail "root store made a nested drive"
grep -qx 'vpod-store 1' "$loc_root/.vpod-store/vpod-owned" || fail "root store marker"
VPOD_DRIVE_MODE=folder ctl unmount "$loc_root"
grep -q '^Album/Root.wav' "$loc_root/.vpod-store/library.manifest" || fail "root song not listed"
python3 -c 'import sys; sys.exit("Album:Root.wav".encode("utf-16le") not in open(sys.argv[1], "rb").read())' "$loc_root/iPod_Control/iTunes/iTunesDB" ||
    fail "root song not in iTunesDB"
same "$loc_root/notes.txt" keep
ln -s "$tmp/outside" "$loc_root/Album/sneaky"
if VPOD_DRIVE_MODE=folder python3 "$tmp/ctl/vpod-drive-ctl" fresh "$loc_root" --yes >"$tmp/rs-out" 2>"$tmp/rs-err"; then
    fail "fresh accepted a symlink inside the root drive"
fi

# A store build never offers catalog downloads and seeds no extensions.
if VPOD_STORE_BUILD=1 python3 "$here/vpod-install-ctl" --list all >"$tmp/store-out" 2>"$tmp/store-err"; then
    fail "store build allowed the online catalog"
fi
grep -q 'store build' "$tmp/store-out" || fail "store refusal did not explain itself"
sb="$tmp/store-build-drive"
VPOD_STORE_BUILD=1 VPOD_DRIVE_MODE=folder ctl init "$sb"
# docs/BUNDLING.md: a store build boots Rockbox by default from its local
# Rockbox zip, with no download; only the online fetch is off.
if VPOD_STORE_BUILD=1 VPOD_ROOT="$root" VPOD_DATA_DIR="$tmp/data" python3 "$tmp/ctl/vpod-drive-ctl" prepare-guest rockbox "$sb" >"$tmp/rb-out" 2>"$tmp/rb-err"; then
    grep -q '"ok": true' "$tmp/rb-out" || { cat "$tmp/rb-out"; fail "store Rockbox prepare returned no body"; }
else
    cat "$tmp/rb-out" "$tmp/rb-err"
    fail "store build could not boot Rockbox from its local zip"
fi
if VPOD_STORE_BUILD=1 VPOD_ROOT="$root" VPOD_DATA_DIR="$tmp/data" python3 "$tmp/ctl/vpod-drive-ctl" update rockbox "$sb" >"$tmp/up-out" 2>"$tmp/up-err"; then
    fail "store build allowed an online firmware update"
fi
cat "$tmp/up-out" "$tmp/up-err" | grep -q 'store build' || fail "update refusal did not explain itself"
[ ! -e "$sb/Reprise/Firmware/reprise.bin" ] || fail "store build seeded proprietary firmware"
[ ! -e "$sb/Reprise/Extensions/equalizer.rvx" ] || fail "store build seeded an extension"

# A foreign .vpod-store is refused and left alone.
bad="$tmp/foreign-location"
mkdir -p "$bad/.vpod-store"
echo mine > "$bad/.vpod-store/mine.txt"
if VPOD_DRIVE_MODE=folder python3 "$tmp/ctl/vpod-drive-ctl" init "$bad/.vpod-store/drive" >"$tmp/bad-out" 2>"$tmp/bad-err"; then
    fail "a foreign .vpod-store was taken over"
fi
same "$bad/.vpod-store/mine.txt" mine

# Start fresh empties only vPod's own drive files, and asks for --yes first.
loc2="$tmp/fresh location"
mkdir -p "$loc2/keepme"
echo keep > "$loc2/keepme/album.wav"
VPOD_DRIVE_MODE=folder ctl init "$loc2/.vpod-store/drive"
VPOD_DRIVE_MODE=folder python3 "$tmp/ctl/vpod-drive-ctl" fresh "$loc2/.vpod-store/drive" \
    >"$tmp/fresh-out" 2>"$tmp/fresh-err" || true
grep -q "passes --yes" "$tmp/fresh-out" || fail "fresh without --yes did not explain itself"
[ -d "$loc2/.vpod-store/drive/iPod_Control" ] || fail "fresh without --yes cleared the drive"
same "$loc2/keepme/album.wav" keep

VPOD_DRIVE_MODE=folder ctl fresh "$loc2/.vpod-store/drive" --yes
[ -d "$loc2/.vpod-store/drive/iPod_Control" ] || fail "fresh did not re-seed the drive"
grep -qx 'vpod-store 1' "$loc2/.vpod-store/vpod-owned" || fail "fresh lost the store marker"
[ ! -e "$loc2/.vpod-store/library.manifest" ] || fail "fresh kept the library manifest"
same "$loc2/keepme/album.wav" keep
[ "$(find "$loc2" -maxdepth 1 -mindepth 1 ! -name '.vpod-store' | wc -l | tr -d ' ')" = 1 ] || \
    fail "fresh changed the folder around the store"

# Root store: the selected folder is the drive, so fresh --yes empties its
# contents (except .vpod-store metadata) and never creates a nested drive.
loc_root="$tmp/root fresh"
mkdir -p "$loc_root/Album"
echo album > "$loc_root/Album/song.wav"
echo note > "$loc_root/notes.txt"
VPOD_DRIVE_MODE=folder ctl init "$loc_root" --location
same "$loc_root/Album/song.wav" album
same "$loc_root/notes.txt" note
VPOD_DRIVE_MODE=folder ctl fresh "$loc_root" --yes
[ ! -e "$loc_root/Album" ] || fail "root fresh kept music in the selected drive"
[ ! -e "$loc_root/notes.txt" ] || fail "root fresh kept a file in the selected drive"
[ -d "$loc_root/iPod_Control" ] || fail "root fresh did not re-seed the drive"
[ "$(cat "$loc_root/.vpod-store/vpod-owned")" = "vpod-store 1" ] || fail "root fresh lost the store marker"
[ ! -e "$loc_root/.vpod-store/drive" ] || fail "root fresh created a nested drive"

# A drive open in Finder refuses to start fresh.
VPOD_DRIVE_MODE=folder ctl mount "$loc2/.vpod-store/drive"
VPOD_DRIVE_MODE=folder python3 "$tmp/ctl/vpod-drive-ctl" fresh "$loc2/.vpod-store/drive" --yes \
    >"$tmp/m-out" 2>"$tmp/m-err" || true
grep -q "Close the Open Drive" "$tmp/m-out" || fail "fresh while mounted did not refuse"
VPOD_DRIVE_MODE=folder ctl unmount "$loc2/.vpod-store/drive"

# The app's own Drive folder empties whole; any other folder is refused.
VPOD_DRIVE_MODE=folder ctl init "$tmp/data/Drive"
echo gone > "$tmp/data/Drive/Import/was.wav"
VPOD_DRIVE_MODE=folder ctl fresh "$tmp/data/Drive" --yes
if [ -e "$tmp/data/Drive/Import/was.wav" ]; then fail "app Drive kept an old file"; fi
[ -d "$tmp/data/Drive/iPod_Control" ] || fail "app Drive was not re-seeded"
plain="$tmp/plain-drive"
mkdir -p "$plain"
if VPOD_DRIVE_MODE=folder python3 "$tmp/ctl/vpod-drive-ctl" fresh "$plain" --yes \
    >"$tmp/p-out" 2>"$tmp/p-err"; then
    fail "fresh ran on a folder that is not vPod's"
fi

# Add To Library: sync --filelist copies picked songs into iPod_Control/Music
# the iTunes way, imports their embedded artwork into iPod_Control/Artwork,
# and never touches artwork or records the library already had. The original
# files stay where the user picked them.
loc3="$tmp/library location"
mkdir -p "$loc3/Notes"
echo keeper > "$loc3/Notes/keepme.txt"
store3="$loc3/.vpod-store/drive"
VPOD_DRIVE_MODE=folder ctl init "$store3"
python3 - "$tmp" <<'PY'
import struct, sys, zlib, os
tmp = sys.argv[1]
os.makedirs(tmp + "/picked", exist_ok=True)

def png(w, h, rgb):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress((b"\0" + bytes(rgb) * w) * h)) + chunk(b"IEND", b""))

def mp3(path, title, cover=None):
    def frame(kind, body):
        return kind + struct.pack(">I", len(body)) + b"\0\0" + body
    frames = frame(b"TIT2", b"\0" + title.encode())
    if cover is not None:
        frames += frame(b"APIC", b"\x01image/png\0\x03" + "Front".encode("utf-16") + b"\0\0" + cover)
    n = len(frames)
    size = bytes([n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n >> 0 & 127])
    open(path, "wb").write(b"ID3\x03\0\0" + size + frames + (b"\xff\xfb\x90\x64" + b"\0" * 413) * 40)

mp3(tmp + "/picked/red.mp3", "Red Song", png(20, 20, (255, 0, 0)))
mp3(tmp + "/picked/bare.mp3", "Bare Song")
mp3(tmp + "/picked/blue.mp3", "Blue Song", png(20, 20, (0, 0, 255)))
PY
list="$tmp/add-list.txt"
: > "$list"
python3 - "$tmp" >>"$list" <<'PY'
import sys
print(sys.argv[1] + "/picked/red.mp3")
print(sys.argv[1] + "/picked/bare.mp3")
PY
VPOD_DRIVE_MODE=folder ctl sync "$store3" --filelist "$list"
[ -f "$store3/iPod_Control/iTunes/iTunesDB" ] || fail "the library was not written"
python3 - "$store3" <<'PY'
import sys, os
store = sys.argv[1]
db = open(store + "/iPod_Control/iTunes/iTunesDB", "rb").read()
assert db[:4] == b"mhbd", db[:4]
assert db[0x30] == 1, "the library is not signed for the drive"
assert ":iPod_Control:Music:".encode("utf-16le") in db, "the imported song is not listed"
art = open(store + "/iPod_Control/Artwork/ArtworkDB", "rb").read()
assert art[:4] == b"mhfd" and b"mhii" in art, "the artwork database is missing or empty"
assert art.count(b"mhii") == 1, f"expected one picture record, got {art.count(b'mhii')}"
pic = store + "/iPod_Control/Artwork/F1055_1.ithmb"
data = open(pic, "rb").read()
assert len(data) == 128 * 128 * 2, f"F1055_1.ithmb is {len(data)} bytes"
open(pic + ".first", "wb").write(data)
PY
# The originals stay where the user picked them; Add To Library copies.
[ -f "$tmp/picked/red.mp3" ] && [ -f "$tmp/picked/bare.mp3" ] || fail "a picked file was moved instead of copied"
[ "$(cat "$loc3/Notes/keepme.txt")" = keeper ] || fail "a file beside the store changed"

# A second import adds a new picture without disturbing the first: the
# picture file only grows, and the first record keeps its bytes.
list2="$tmp/add-list-2.txt"
python3 - "$tmp" >"$list2" <<'PY'
import sys
print(sys.argv[1] + "/picked/blue.mp3")
PY
VPOD_DRIVE_MODE=folder ctl sync "$store3" --filelist "$list2"
python3 - "$store3" <<'PY'
import sys
store = sys.argv[1]
art = open(store + "/iPod_Control/Artwork/ArtworkDB", "rb").read()
assert art.count(b"mhii") == 2, f"expected two picture records, got {art.count(b'mhii')}"
pic = store + "/iPod_Control/Artwork/F1055_1.ithmb"
data = open(pic, "rb").read()
assert len(data) == 2 * 128 * 128 * 2, f"F1055_1.ithmb is {len(data)} bytes"
first = open(pic + ".first", "rb").read()
assert data[:len(first)] == first, "the first import's picture was rewritten"
assert art.index(b"mhii") >= 0 and art.rindex(b"mhii") > art.index(b"mhii"), "picture order not append-only"
PY
echo "test-drive-safety: PASS"
