#!/bin/sh
# Host test for the front end's wedge guard signals (wedge_guard.h).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$here/.." \
    "$here/test-wedge-guard.c" -o "$out"
"$out"
