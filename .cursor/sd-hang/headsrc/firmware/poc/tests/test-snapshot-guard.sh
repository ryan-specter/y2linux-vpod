#!/bin/sh
# Host test for the guest snapshot guard: a fresh snapshot is kept, while one
# older than the image or either sync marker is dropped before the runtime
# resumes it. Run from the repository root or by absolute path.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -I"$here/.." \
    "$here/../snapshot_guard.c" "$here/test-snapshot-guard.c" \
    -o "$tmp/test-snapshot-guard"
"$tmp/test-snapshot-guard"
