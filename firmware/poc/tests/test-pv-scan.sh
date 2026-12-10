#!/bin/sh
# Host unit test for pv_patch_scan(), pv_is_entry(), pv_emulate(), and pv_trap().
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$runner" "$here/test-pv-scan.c" "$runner/pv.c" "$runner/vcpu.c" \
    "$runner/armemu.c" -o "$out"
"$out"
