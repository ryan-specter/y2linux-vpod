#!/bin/sh
# Checks the compatibility layer's firmware patches (image_patch.c).
#
# What it proves: a patch set is written only when every ORIGINAL word is in
# the image, and a refused set changes no byte. That is what lets a modified
# firmware (a retail revision, another model) boot unpatched instead of being
# damaged by a set meant for a different build.
#
# Usage: sh firmware/poc/tests/test-patches.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
root=$(cd "$poc/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

cc -O2 -Wall -Wextra -Werror -I"$root/firmware/runner" \
    -o "$tmp/test-patches" "$poc/test-patches.c" "$root/firmware/runner/image_patch.c" ||
    fail "test-patches does not build"

# The test writes its patch files into the working directory, so give it one of
# its own: a failed run must not leave files in the source tree.
cd "$tmp"
"./test-patches" || fail "a patch check failed"

echo "PASS: test-patches"
