#!/bin/sh
# test-native-library: a drive synced by a real computer keeps its own library.
# Adoption into vPod's store copies the native iTunesDB, ArtworkDB and identity
# files, indexes only the drive's Music tracks, preserves the native database
# when the Mac app passes a different --guid, and serves the native paths
# (including Games_RO, Recordings and Notes) through the virtual disk.
# Also checks that a fresh drive gets SysInfo, SysInfoExtended and iTunesPrefs.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-native-library.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O1 -Wall -Wextra -Werror -o "$tmp/podium-library" "$here/../podium-library.c"
cc -std=gnu99 -O1 -Wall -Wextra -I"$here/../../runner" \
    "$here/test-native-vdisk.c" "$here/../../runner/vdisk.c" -o "$tmp/vdisk-check"
python3 "$here/test-native-library.py" "$tmp/podium-library" "$here/../sign-db.py" "$tmp/vdisk-check"
