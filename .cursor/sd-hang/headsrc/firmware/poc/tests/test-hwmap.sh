#!/bin/sh
# test-hwmap: the map must validate, and the page must match the data.
#
# Two things are asserted:
#   1. `tools/hwmap check` passes: every row's source exists and still contains
#      the evidence text it cites, so no fact outlives the code that proved it.
#   2. `tools/hwmap doc` is idempotent against what is committed: regenerating
#      the page changes nothing, so docs/HARDWARE-MAP.md cannot drift.
#
# It reads files only; it never touches the player.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)

fail() { printf 'test-hwmap: %s\n' "$1" >&2; exit 1; }

[ -x "$ROOT/tools/hwmap" ] || fail "tools/hwmap is not executable"
"$ROOT/tools/hwmap" check || fail "tools/hwmap check failed"
[ -s "$ROOT/docs/HARDWARE-MAP.md" ] || fail "docs/HARDWARE-MAP.md is missing"

before=$(cksum "$ROOT/docs/HARDWARE-MAP.md")
"$ROOT/tools/hwmap" doc >/dev/null || fail "tools/hwmap doc failed"
after=$(cksum "$ROOT/docs/HARDWARE-MAP.md")
[ "$before" = "$after" ] || fail "docs/HARDWARE-MAP.md was stale; it is regenerated now"

# A row must never name another project: the map is about the device.
if grep -Eiq 'rockbox|github\.com|ported from|based on' "$ROOT/hardware/ipod-map.tsv"; then
	fail "hardware/ipod-map.tsv carries a reference project name (AGENTS.md 1)"
fi

printf 'test-hwmap: ok\n'
