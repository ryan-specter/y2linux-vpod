#!/bin/sh
# Host test for the Y2 folder-disk selection (SD root preference + fallback).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -I"$root/firmware/poc" \
    "$here/test-folder-disk.c" -o "$tmp/test-folder-disk"
"$tmp/test-folder-disk"
