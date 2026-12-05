#!/bin/sh
# test-extents: the disk extent map on the host (firmware/poc/test-extents.c).
#
# Compiles the map's module from the runner sources with the test's own main
# and runs it: a read outside an extent keeps the drive's bytes, a read inside
# it answers the store's, a straddling read splits correctly, a write mirrors
# into the store, and a map naming a missing store loads nothing. No
# privileges, no player, nothing outside a temporary directory.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc=${CC:-cc}
$cc -O1 -Wall -Wextra -o "$tmp/test-extents" \
    "$here/../test-extents.c" "$here/../../runner/disk_extent.c"
"$tmp/test-extents"
