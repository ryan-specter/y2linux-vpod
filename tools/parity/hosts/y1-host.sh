#!/bin/sh
# parity-host: y1
# Built-in Y1 host check: no Y1 worktree or attached Y1 device is available
# on this Mac, so every row is skipped with the reason.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "y1-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
log="$evdir/y1-host.log"
rowsfile="$evdir/rows.json"
reason="no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane"
printf '%s\n' "$reason" >"$log"
logrel=$(parity_rel "$log")
parity_skip_all_rows "$rowsfile" "no Y1 worktree or attached Y1 device on this Mac" "$logrel"
parity_emit skip "$reason" "$logrel" "$rowsfile"
exit 0
