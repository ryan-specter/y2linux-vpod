#!/bin/sh
# vPod's store in a folder the user chose: foreign files survive the guest
# (test-vpod-store.c), and media dropped there joins the library unmoved.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-vpod-store.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cc -std=gnu99 -O1 -Wall -Wextra -I"$here/../../runner" \
    "$here/test-vpod-store.c" "$here/../../runner/vdisk.c" -o "$tmp/test"
mkdir "$tmp/disk"
"$tmp/test" "$tmp/disk"

lib="$tmp/podium-library"
cc -std=gnu99 -O1 -Wall -Wextra -Werror -o "$lib" "$here/../podium-library.c"
guid=000A2700137F2820
loc="$tmp/Music Box"
mkdir -p "$loc/Album" "$loc/Import" "$loc/Music/YTMusic"
python3 - "$tmp/one.wav" <<'PY'
import sys, wave
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
    w.writeframes(b"\1\0" * 8820)
PY
cp "$tmp/one.wav" "$loc/Album/First.wav"
cp "$tmp/one.wav" "$loc/Import/Second.wav"
cp "$tmp/one.wav" "$loc/Music/YTMusic/Third.wav"
echo mine > "$loc/notes.txt"
state() { (cd "$loc" && find . ! -path './.vpod-store*' ! -path . | sort && cksum notes.txt Album/* Import/* Music/YTMusic/*); }
before=$(state)
echo "$before" | grep -q First.wav || fail "no listing"

drive=$("$lib" --store "$loc")
[ "$drive" = "$loc" ] || fail "drive path $drive"
db="$drive/iPod_Control/iTunes/iTunesDB"
has() { "$lib" --contains "$db" "$1"; }
# The arguments an older caller would pass must not reach outside the store.
build() { "$lib" --guid $guid --ingest "$loc/Import" --views "$loc/Album" "$drive" "$loc/list" "$loc" >/dev/null; }

build
has ":Album:First.wav" || fail "selected-folder song not listed"
has ":Second.wav" || fail "Import song not moved into the drive"
grep -q "^Album/First.wav	$loc/Album/First.wav$" "$loc/.vpod-store/library.manifest" || fail "manifest"
[ ! -e "$loc/Import/Second.wav" ] || fail "Import song was not ingested"
[ -f "$loc/Second.wav" ] || fail "Import song not moved to the drive root"
"$lib" "$drive" x | grep -q unchanged || fail "second run rebuilt"

cp "$tmp/one.wav" "$loc/Fourth.wav"
build
has ":Fourth.wav" || fail "new song not listed"

# A computer's database: widen the header so it counts as one.
python3 - "$db" <<'PY'
import struct, sys
b = bytearray(open(sys.argv[1], "rb").read())
h = struct.unpack_from("<I", b, 4)[0]
b[h:h] = bytes(0xf4 - h)
struct.pack_into("<II", b, 4, 0xf4, len(b))
struct.pack_into("<I", b, 0x10, 0x75)
open(sys.argv[1], "wb").write(b)
PY
cp "$tmp/one.wav" "$loc/Fifth.wav"
rm "$loc/Fourth.wav"
build
has ":Fifth.wav" || fail "song not merged into a synced database"
has ":Album:First.wav" || fail "merge lost a song"
! has ":Fourth.wav" || fail "removed song still listed"

# Legacy installs keep using their nested drive and do not move files.
mkdir -p "$tmp/legacy/.vpod-store/drive"
printf 'vpod-store 1\n' > "$tmp/legacy/.vpod-store/vpod-owned"
old=$("$lib" --store "$tmp/legacy")
[ "$old" = "$tmp/legacy/.vpod-store/drive" ] || fail "legacy drive path $old"

mkdir -p "$tmp/taken/.vpod-store"
! "$lib" --store "$tmp/taken" 2>/dev/null || fail "foreign .vpod-store was taken"
echo "PASS: selected folder is the drive; legacy stores still work"
