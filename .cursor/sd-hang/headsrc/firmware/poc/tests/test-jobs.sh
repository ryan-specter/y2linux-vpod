#!/bin/sh
# Host test: programs that work for the guest while it runs (runner/jobs.c).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$runner" "$here/test-jobs.c" "$runner/jobs.c" -o "$tmp/test-jobs"
"$tmp/test-jobs" "$tmp"
