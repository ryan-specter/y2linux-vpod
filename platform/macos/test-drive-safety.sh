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

# A store build never offers catalog downloads and seeds no extensions.
if VPOD_STORE_BUILD=1 python3 "$here/vpod-install-ctl" --list all >"$tmp/store-out" 2>"$tmp/store-err"; then
    fail "store build allowed the online catalog"
fi
grep -q 'store build' "$tmp/store-out" || fail "store refusal did not explain itself"
sb="$tmp/store-build-drive"
VPOD_STORE_BUILD=1 VPOD_DRIVE_MODE=folder ctl init "$sb"
if VPOD_STORE_BUILD=1 VPOD_ROOT="$root" VPOD_DATA_DIR="$tmp/data" python3 "$tmp/ctl/vpod-drive-ctl" prepare-guest rockbox "$sb" >"$tmp/rb-out" 2>"$tmp/rb-err"; then
    fail "store build allowed an online Rockbox download"
fi
cat "$tmp/rb-out" "$tmp/rb-err" | grep -q 'store build' || fail "Rockbox refusal did not explain itself"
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

echo "test-drive-safety: PASS"
