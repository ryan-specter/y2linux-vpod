#!/bin/sh
# fps-gate — cross-host high-FPS regression gate (parity check module).
#
# Contract: tools/parity/checks/fps-gate.sh --host <id> --out <dir>
#   Writes <out>/fps-gate-<id>.json = {"check":"fps-gate","host","status":
#   "pass|fail|skip","detail","evidence","at"} and raw evidence under
#   <out>/evidence/fps-gate-<id>/. Exit 0 for pass/skip, 1 for fail.
#
# Extra option:
#   --update-baseline   record a dated baseline for --host from this
#                       measurement in tools/parity/checks/fps/baseline.json
#
# Measures the guest present cadence of the production Classic runner +
# RepriseOS headless on macos (menu idle, dense wheel-driven list scroll, video
# playback at the native 25 fps), compares with the dated baseline minus the
# documented tolerance and the 25 fps video floor, and skips hosts that cannot
# be run from this machine with a reason (iridium-y2 is probed over SSH with a
# short ConnectTimeout). All numbers are present-interval estimates from the
# runner frameout stream, not sub-frame latency or the panel refresh rate.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=${VPOD_PARITY_ROOT:-$(CDPATH= cd -- "$here/../../.." && pwd)}
py="$here/fps/fps_gate.py"

if ! command -v python3 >/dev/null 2>&1; then
    host=""
    out=""
    while [ $# -gt 0 ]; do
        case "$1" in
            --host) host=${2:-}; shift 2 ;;
            --host=*) host=${1#*=}; shift ;;
            --out) out=${2:-}; shift 2 ;;
            --out=*) out=${1#*=}; shift ;;
            --update-baseline) shift ;;
            *) shift ;;
        esac
    done
    [ -n "$host" ] && [ -n "$out" ] || { echo "fps-gate: --host and --out are required" >&2; exit 2; }
    mkdir -p "$out"
    now=$(date -u +%Y-%m-%dT%H:%M:%SZ)
    cat >"$out/fps-gate-$host.json" <<EOF
{"check":"fps-gate","host":"$host","status":"skip","detail":"python3 not available on this host","evidence":"","at":"$now"}
EOF
    exit 0
fi

exec python3 "$py" "$@"
