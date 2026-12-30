#!/bin/sh
# Build and run the live folder-as-FAT32-drive test.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-folder-drive.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -O2 -Wall -Wextra -I"$here/../../runner" \
    "$here/test-folder-drive.c" "$here/../../runner/vdisk.c" -o "$tmp/test-folder-drive"
"$tmp/test-folder-drive"
