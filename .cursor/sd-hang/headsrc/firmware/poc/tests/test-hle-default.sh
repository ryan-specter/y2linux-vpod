#!/bin/sh
# Host test for the HLE policy: no hook unless HLE names one, and a named
# hook still needs the recorded prologue. Needs no player and no mapped page.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror \
    -I"$runner" "$here/test-hle-default.c" "$runner/hle.c" -lm -o "$out"
"$out"
