#!/bin/sh
# Proves the databases podium-library writes are readable by the library sync
# programs use: builds a small library and an empty one (the database a card
# setup writes), then parses both with libgpod in a Linux container. Needs cc,
# python3 and docker; says so and skips (exit 0) when docker is unavailable.
#
# Usage: sh firmware/poc/tests/test-itunesdb.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
src="$here/../podium-library.c"
check="$here/check-itunesdb.c"
# The container must be able to see the tree: on macOS only paths under the
# user's home are shared with the Linux VM by default, not /var/folders.
base=$(cd "$here/../.." && pwd)/.cache/tests
mkdir -p "$base"
tmp=$(mktemp -d "$base/itunesdb-XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/music" "$tmp/disk" "$tmp/empty-music" "$tmp/empty-disk"

fail() { echo "FAIL: $*" >&2; exit 1; }

if ! command -v docker >/dev/null 2>&1 || ! docker info >/dev/null 2>&1; then
    echo "test-itunesdb: skipped (no docker)"
    exit 0
fi

cc -std=gnu99 -O2 -Wall -Wextra -o "$tmp/podium-library" "$src" || fail "build failed"
python3 - "$tmp" <<'PY'
import math, os, struct, sys, wave
root = sys.argv[1]
for name, hz in (("one.wav", 440), ("two.wav", 660)):
    with wave.open(os.path.join(root, "music", name), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
        w.writeframes(b"".join(struct.pack("<h", int(5000 * math.sin(2 * math.pi * hz * i / 44100)))
                               for i in range(44100)))
PY
"$tmp/podium-library" "$tmp/disk" "$tmp/manifest" "$tmp/music" > /dev/null || fail "library build failed"
# The setup's database: no tracks, and still a database libgpod accepts.
"$tmp/podium-library" --force "$tmp/empty-disk" "$tmp/empty-manifest" "$tmp/empty-music" > /dev/null ||
    fail "empty library build failed"
[ -s "$tmp/empty-disk/iPod_Control/iTunes/iTunesDB" ] || fail "no empty iTunesDB"

# The container gets the tree read-only and its own compiler and libgpod.
docker run --rm --network host -v "$tmp":/w:ro -v "$here":/t:ro debian:bookworm bash -lc '
    apt-get -o Acquire::Retries=10 update -qq >/dev/null 2>&1
    DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq \
        libgpod-dev gcc pkg-config >/dev/null 2>&1
    gcc /t/check-itunesdb.c -o /tmp/check $(pkg-config --cflags --libs libgpod-1.0 glib-2.0) &&
        /tmp/check /w/disk &&
        /tmp/check /w/empty-disk' > "$tmp/result.txt" 2>"$tmp/error.txt" || {
    cat "$tmp/error.txt" >&2
    fail "libgpod could not parse the database"
}

grep -q "^tracks: 2$" "$tmp/result.txt" || {
    cat "$tmp/result.txt" >&2
    fail "libgpod saw the wrong track count"
}
grep -q "one" "$tmp/result.txt" || fail "libgpod did not list a track title"
grep -q "^tracks: 0$" "$tmp/result.txt" || {
    cat "$tmp/result.txt" >&2
    fail "libgpod did not parse the empty database a card setup writes"
}

echo "test-itunesdb: ok"
