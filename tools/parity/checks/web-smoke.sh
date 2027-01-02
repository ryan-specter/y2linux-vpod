#!/bin/sh
# tools/parity/checks/web-smoke.sh — web host (WASM) parity check.
#
# Measures the browser/WASM build in headless Chrome over CDP with real input
# automation and screenshots: boot time, click-wheel input, FPS vs the macOS
# baseline, vPod Play game launch with progress/ETA, the full Play flow
# (stage -> auto-launch -> Back To Games -> second game launch -> guest exit)
# and the non-Games menu divert (helper extension).
#
# Contract: --host <id> --out <dir>; writes <out>/web-smoke-<host>.json
#   {"check","host","status":"pass|fail|skip","detail","evidence","at",rows}
# and raw evidence (screenshots, metrics.json, summary.json, provenance.json,
# log.txt, runner-log.txt) under <out>/evidence/web-smoke-<host>/.
# Exit 0 pass/skip, 1 fail.
#
# Host: "web" (this check only measures the web host; the 8 native matrix
# hosts are a documented skip when this module is run through the harness).
#
# Options (env fallback in brackets):
#   --url URL               stable web build URL [VPOD_WEB_URL]
#   --provenance FILE|JSON  verified build provenance: JSON with
#                           {url?, built_at?, git_head?, files:{path:sha256}}
#                           (a `sha256` map is also accepted)
#                           [VPOD_WEB_PROVENANCE]
#   --allow-unverified      diagnostic only: measure without provenance
#                           [VPOD_WEB_ALLOW_UNVERIFIED=1]
#   --seconds N             fps measurement window (default 4) [VPOD_WEB_SECONDS]
#   --game NAME|ID          first Play title [VPOD_WEB_GAME]
#   --game2 NAME|ID         second Play title [VPOD_WEB_GAME2]
#   --chrome PATH           Chrome/Chromium executable [VPOD_WEB_CHROME]
#   --headed                run a headed Chrome (default headless=new)
#   --keep                  keep the temporary Chrome profile
#
# Refuses to measure without a URL and verified provenance: a moving build
# (served sha256 differs from provenance, or changes during the 1.5 s stability
# re-fetch) fails with a provenance mismatch and is never measured.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=${VPOD_PARITY_ROOT:-$(CDPATH= cd -- "$here/../../.." && pwd)}
check=web-smoke
driver="$here/web/web_smoke.mjs"

host=""
out=""
url=${VPOD_WEB_URL:-}
provenance=${VPOD_WEB_PROVENANCE:-}
allow_unverified=${VPOD_WEB_ALLOW_UNVERIFIED:-0}
seconds=${VPOD_WEB_SECONDS:-}
game=${VPOD_WEB_GAME:-}
game2=${VPOD_WEB_GAME2:-}
chrome=${VPOD_WEB_CHROME:-}
timeout_game=${VPOD_WEB_TIMEOUT_GAME:-}
timeout_boot=${VPOD_WEB_TIMEOUT_BOOT:-}
timeout_step=${VPOD_WEB_TIMEOUT_STEP:-}
headed=0
keep=0

while [ $# -gt 0 ]; do
    case "$1" in
        --host) [ $# -ge 2 ] || { echo "web-smoke: --host needs a value" >&2; exit 2; }; host=$2; shift 2 ;;
        --host=*) host=${1#*=}; shift ;;
        --out) [ $# -ge 2 ] || { echo "web-smoke: --out needs a value" >&2; exit 2; }; out=$2; shift 2 ;;
        --out=*) out=${1#*=}; shift ;;
        --url) [ $# -ge 2 ] || { echo "web-smoke: --url needs a value" >&2; exit 2; }; url=$2; shift 2 ;;
        --url=*) url=${1#*=}; shift ;;
        --provenance) [ $# -ge 2 ] || { echo "web-smoke: --provenance needs a value" >&2; exit 2; }; provenance=$2; shift 2 ;;
        --provenance=*) provenance=${1#*=}; shift ;;
        --allow-unverified) allow_unverified=1; shift ;;
        --seconds) [ $# -ge 2 ] || { echo "web-smoke: --seconds needs a value" >&2; exit 2; }; seconds=$2; shift 2 ;;
        --seconds=*) seconds=${1#*=}; shift ;;
        --game) [ $# -ge 2 ] || { echo "web-smoke: --game needs a value" >&2; exit 2; }; game=$2; shift 2 ;;
        --game=*) game=${1#*=}; shift ;;
        --game2) [ $# -ge 2 ] || { echo "web-smoke: --game2 needs a value" >&2; exit 2; }; game2=$2; shift 2 ;;
        --game2=*) game2=${1#*=}; shift ;;
        --chrome) [ $# -ge 2 ] || { echo "web-smoke: --chrome needs a value" >&2; exit 2; }; chrome=$2; shift 2 ;;
        --chrome=*) chrome=${1#*=}; shift ;;
        --timeout-game) [ $# -ge 2 ] || { echo "web-smoke: --timeout-game needs a value" >&2; exit 2; }; timeout_game=$2; shift 2 ;;
        --timeout-game=*) timeout_game=${1#*=}; shift ;;
        --timeout-boot) [ $# -ge 2 ] || { echo "web-smoke: --timeout-boot needs a value" >&2; exit 2; }; timeout_boot=$2; shift 2 ;;
        --timeout-boot=*) timeout_boot=${1#*=}; shift ;;
        --timeout-step) [ $# -ge 2 ] || { echo "web-smoke: --timeout-step needs a value" >&2; exit 2; }; timeout_step=$2; shift 2 ;;
        --timeout-step=*) timeout_step=${1#*=}; shift ;;
        --headed) headed=1; shift ;;
        --keep) keep=1; shift ;;
        *) echo "web-smoke: unknown argument: $1" >&2; exit 2 ;;
    esac
done
[ -n "$host" ] && [ -n "$out" ] || { echo "web-smoke: --host and --out are required" >&2; exit 2; }
mkdir -p "$out" "$out/logs" "$out/evidence"

relpath() {
    case "$1" in
        "$root"/*) printf '%s\n' "${1#"$root"/}" ;;
        *) printf '%s\n' "$1" ;;
    esac
}

emit_skip() {
    detail=$1
    log="$out/logs/$check-$host.log"
    printf '%s\n' "$detail" > "$log"
    ev=$(relpath "$log")
    if command -v python3 >/dev/null 2>&1 && [ -f "$root/tools/parity/lib/emit.py" ]; then
        python3 "$root/tools/parity/lib/emit.py" --out "$out" --check "$check" --host "$host" \
            --status skip --detail "$detail" --evidence "$ev" >/dev/null
    else
        safe=$(printf '%s' "$detail" | tr '\n"' '  ')
        now=$(date -u +%Y-%m-%dT%H:%M:%SZ)
        cat > "$out/$check-$host.json" <<EOF
{"check":"$check","host":"$host","status":"skip","detail":"$safe","evidence":"$ev","at":"$now"}
EOF
    fi
    exit 0
}

# Only the web host is measured here; the native matrix hosts are not.
case "$host" in
    web) ;;
    macos|linux|windows|android|ios|iridium-y2|y2reborn-sdk|y1)
        emit_skip "web-smoke measures the web host (WASM build in a browser); host '$host' is not a web target — run tools/parity/checks/web-smoke.sh --host web --url <stable-url> --provenance <file>"
        ;;
    *)
        emit_skip "unknown host '$host' (web-smoke expects --host web)"
        ;;
esac

[ -n "$url" ] || emit_skip "no stable web build URL (set VPOD_WEB_URL or pass --url); waiting for VPOD-46/47 stable build URL/port"
if [ -z "$provenance" ] && [ "$allow_unverified" != 1 ]; then
    emit_skip "no verified build provenance (set VPOD_WEB_PROVENANCE or pass --provenance <file|json>; refusing to measure an unverified or moving build — pass --allow-unverified only for a diagnostic run)"
fi
if ! command -v node >/dev/null 2>&1; then
    emit_skip "node not available on this host (web-smoke needs node >= 22 with WebSocket for CDP)"
fi
if ! node -e 'process.exit(typeof WebSocket === "function" && typeof fetch === "function" ? 0 : 1)' >/dev/null 2>&1; then
    emit_skip "node $(node --version 2>/dev/null) lacks built-in WebSocket/fetch (web-smoke needs node >= 22)"
fi
[ -f "$driver" ] || emit_skip "web-smoke driver missing at $driver"

set -- --host "$host" --out "$out" --root "$root" --url "$url"
[ -n "$provenance" ] && set -- "$@" --provenance "$provenance"
[ "$allow_unverified" = 1 ] && set -- "$@" --allow-unverified
[ -n "$seconds" ] && set -- "$@" --seconds "$seconds"
[ -n "$game" ] && set -- "$@" --game "$game"
[ -n "$game2" ] && set -- "$@" --game2 "$game2"
[ -n "$chrome" ] && set -- "$@" --chrome "$chrome"
[ -n "$timeout_game" ] && set -- "$@" --timeout-game "$timeout_game"
[ -n "$timeout_boot" ] && set -- "$@" --timeout-boot "$timeout_boot"
[ -n "$timeout_step" ] && set -- "$@" --timeout-step "$timeout_step"
[ "$headed" = 1 ] && set -- "$@" --headed
[ "$keep" = 1 ] && set -- "$@" --keep

exec node "$driver" "$@"
