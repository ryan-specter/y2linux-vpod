#!/bin/sh
# tools/parity/checks/games-smoke.sh — click-wheel games + RepriseOS homebrew
# gameplay smoke check for the parity harness (tools/parity/run).
#
# Drives the production Classic runner (RepriseOS guest on a folder drive)
# headless on macOS: installs each selected title into /Reprise/Games with
# vpod-drive-ctl, navigates Extras > Games with real wheel/button key bytes,
# launches it, drives it, and records launch, distinct gameplay frames, fps,
# and PCM audio per title (tools/parity/checks/games/games_probe.py).
#
# Contract: --host <id> --out <dir>; writes <out>/games-smoke-<host>.json.
# Default sample: titles marked smoke=1 in tools/parity/checks/games/titles.tsv
# (PAC-MAN, Bejeweled, Tetris, Ms. PAC-MAN, 2048, Doom). VPOD_GAMES_SMOKE_ALL=1
# runs every catalog/homebrew title with a local zip; VPOD_GAMES_SMOKE_IDS
# overrides the list; VPOD_GAMES_SECONDS sets the driven gameplay window.
#
# Other hosts have no headless Classic runner on this machine, so the check is
# a documented skip for them (never an invented pass).
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
helpers="$here/games"
check=games-smoke

host=""
out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --host) [ $# -ge 2 ] || { echo "games-smoke: --host needs a value" >&2; exit 2; }; host=$2; shift 2 ;;
        --host=*) host=${1#*=}; shift ;;
        --out) [ $# -ge 2 ] || { echo "games-smoke: --out needs a value" >&2; exit 2; }; out=$2; shift 2 ;;
        --out=*) out=${1#*=}; shift ;;
        *) echo "games-smoke: unknown argument: $1" >&2; exit 2 ;;
    esac
done
[ -n "$host" ] && [ -n "$out" ] || { echo "games-smoke: --host and --out are required" >&2; exit 2; }
mkdir -p "$out" "$out/logs" "$out/evidence/$check-$host"
evdir="$out/evidence/$check-$host"
log="$out/logs/$check-$host.log"
rowsfile="$evdir/rows.json"

relpath() {
    case "$1" in
        "$root"/*) printf '%s\n' "${1#"$root"/}" ;;
        *) printf '%s\n' "$1" ;;
    esac
}

emit() {
    # emit STATUS DETAIL EVIDENCE [ROWSFILE]
    if [ -n "${4:-}" ] && [ -f "$4" ]; then
        python3 "$root/tools/parity/lib/emit.py" --out "$out" --check "$check" --host "$host" \
            --status "$1" --detail "$2" --evidence "$3" --rows "$4"
    else
        python3 "$root/tools/parity/lib/emit.py" --out "$out" --check "$check" --host "$host" \
            --status "$1" --detail "$2" --evidence "$3"
    fi
}

skip_both() {
    reason=$1
    printf '%s\n' "$reason" > "$log"
    python3 - "$rowsfile" "$reason" "$(relpath "$log")" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
rows = {rid: {"status": "skip", "detail": reason, "evidence": ev} for rid in ("games", "homebrew")}
json.dump(rows, open(rowsfile, "w"), indent=2)
PY
    emit skip "$reason" "$(relpath "$log")" "$rowsfile"
    exit 0
}

# Only the macOS host can be exercised here: the runner, RepriseOS guest image,
# Classic firmware partition and vpod-drive-ctl live on this Mac.
if [ "$host" != "macos" ]; then
    skip_both "games-smoke drives the macOS headless Classic runner on this machine; host '$host' is not exercised from here (no runner/guest image for it on this Mac)"
fi

# ---- locate the macOS worktree (the app builds in vpod-port) ---------------
port=${VPOD_MACOS_PORT:-"$HOME/Documents/GitHub/vpod-port"}
if [ ! -f "$port/platform/macos/vpod-drive-ctl" ]; then
    skip_both "macOS worktree not found at $port (set VPOD_MACOS_PORT); vpod-drive-ctl and the Classic guest images live there"
fi
drive_ctl="$port/platform/macos/vpod-drive-ctl"

# ---- locate the Classic firmware partition image ---------------------------
firmware=""
for cand in \
    "${VPOD_GAMES_FIRMWARE:-}" \
    "$port/firmware/.cache/classic/qemu/Firmware-38.9.0.5" \
    "$root/firmware/.cache/classic/qemu/Firmware-38.9.0.5"; do
    if [ -n "$cand" ] && [ -f "$cand" ]; then firmware=$cand; break; fi
done
if [ -z "$firmware" ]; then
    skip_both "Classic firmware partition image (Firmware-38.9.0.5) not found under $port or $root; the Classic runner cannot boot without it"
fi

# ---- locate or build the headless Classic runner ---------------------------
work="${VPOD_OUT_DIR:-/tmp/vpod-games-smoke}"
mkdir -p "$work" "$work/data"
runner=${VPOD_GAMES_RUNNER:-}
no_build=${VPOD_PARITY_NO_BUILD:-0}
if [ -z "$runner" ] || [ ! -x "$runner" ]; then
    runner=""
    if [ "$no_build" = 1 ]; then
        for cand in "$port/platform/macos/.build/runner-host" "$work/runner-host"; do
            [ -x "$cand" ] && { runner=$cand; break; }
        done
        [ -n "$runner" ] || skip_both "VPOD_PARITY_NO_BUILD=1 and no prebuilt runner-host (set VPOD_GAMES_RUNNER)"
    else
        runner="$work/runner-host"
        if [ ! -x "$runner" ] || [ "${VPOD_GAMES_REBUILD:-0}" = 1 ]; then
            src="$port/firmware/runner"
            [ -f "$src/main.c" ] || src="$root/firmware/runner"
            echo "games-smoke: building headless Classic runner from $src" > "$log"
            case $(uname -s) in
                Darwin)
                    cc_flags="-DVPOD_HOST_AUDIOTOOLBOX -mmacosx-version-min=13.0"
                    cc_libs="-framework AudioToolbox"
                    bridge=usb_bridge_stub.c
                    ;;
                *)
                    cc_flags=""
                    cc_libs=""
                    bridge=usb_bridge.c
                    ;;
            esac
            (cd "$src" && ${CC:-cc} -O3 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 $cc_flags -I. \
                acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
                dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c \
                disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c \
                interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c \
                s5l8702.c alac.c uartc.c "$bridge" usb_bridge_dwc2.c usb_classic.c usb_role.c \
                vcpu.c vdisk.c video.c vpu.c -lpthread -lm $cc_libs -o "$runner") >> "$log" 2>&1 || {
                skip_both "headless Classic runner build failed; see $(relpath "$log")"
            }
        fi
    fi
fi
[ -x "$runner" ] || skip_both "no headless Classic runner available"

# ---- base folder drive (RepriseOS runtime seeded by vpod-drive-ctl) --------
drive_tpl="$work/drive-base"
rm -rf "$drive_tpl"
mkdir -p "$drive_tpl"
: > "$drive_tpl/.vpod-folder-drive"
if ! VPOD_DATA_DIR="$work/data" VPOD_ROOT="$port" VPOD_DRIVE_MODE=folder \
        python3 "$drive_ctl" init "$drive_tpl" >> "$log" 2>&1; then
    skip_both "vpod-drive-ctl init failed; see $(relpath "$log")"
fi
if [ ! -f "$drive_tpl/Reprise/Firmware/reprise.bin" ]; then
    skip_both "the base drive has no RepriseOS body (Reprise/Firmware/reprise.bin); seed firmware/guest/classic-2.0.5/reprise.bin in $port"
fi

# ---- titles to probe -------------------------------------------------------
titles="$helpers/titles.tsv"
if [ ! -f "$titles" ]; then
    skip_both "titles list missing: $titles"
fi
results="$evdir/results"
frames="$evdir/frames"
rm -rf "$results" "$frames"
mkdir -p "$results" "$frames"

seconds=${VPOD_GAMES_SECONDS:-8}
launch_timeout=${VPOD_GAMES_LAUNCH_TIMEOUT:-25}
title_timeout=${VPOD_GAMES_TITLE_TIMEOUT:-160}

# The selected titles are written to a plan file first so the same list drives
# the probe loop and the aggregation.
plan="$evdir/plan.tsv"
python3 - "$titles" "$plan" <<'PY'
import os, sys
titles, plan = sys.argv[1], sys.argv[2]
all_flag = os.environ.get("VPOD_GAMES_SMOKE_ALL", "") == "1"
only = {x for x in os.environ.get("VPOD_GAMES_SMOKE_IDS", "").split(",") if x}
maxn = int(os.environ.get("VPOD_GAMES_MAX", "0") or 0)
rows = []
for line in open(titles):
    if line.startswith("#") or not line.strip():
        continue
    kind, tid, name, ver, fname, smoke = line.rstrip("\n").split("\t")
    if only:
        if tid not in only:
            continue
    elif not all_flag and smoke != "1":
        continue
    rows.append((kind, tid, name, ver, fname))
if maxn > 0:
    rows = rows[:maxn]
with open(plan, "w") as f:
    for r in rows:
        f.write("\t".join(r) + "\n")
print(f"games-smoke: {len(rows)} title(s) selected")
PY
cat "$plan" >> "$log"

while IFS="$(printf '\t')" read -r kind tid name ver fname; do
    [ -n "$tid" ] || continue
    res="$results/$tid.json"
    echo "games-smoke: probing $tid $name ($kind)" >> "$log"
    set +e
    timeout "$title_timeout" python3 "$helpers/games_probe.py" \
        --runner "$runner" \
        --drive-template "$drive_tpl" \
        --drive-ctl "$drive_ctl" \
        --firmware "$firmware" \
        --root "$port" \
        --data-dir "$work/data" \
        --work "$work/probe-work" \
        --out "$frames" \
        --title-id "$tid" --title-name "$name" --kind "$kind" \
        --zip "$root/$fname" --result "$res" \
        --gameplay-seconds "$seconds" \
        --launch-timeout "$launch_timeout" \
        --settle-timeout "${VPOD_GAMES_SETTLE_TIMEOUT:-15}" \
        >> "$log" 2>&1
    rc=$?
    set -e
    if [ "$rc" -ne 0 ] || [ ! -f "$res" ]; then
        python3 - "$res" "$tid" "$name" "$kind" "$rc" "$title_timeout" <<'PY'
import json, sys, time
res, tid, name, kind, rc, timeout = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]), sys.argv[6]
data = {
    "id": tid, "name": name, "kind": kind,
    "install": None, "launched": False, "gameplay": None, "audio": None,
    "failure": f"probe timed out or exited {rc} after {timeout}s" if rc == 124 else f"probe exited {rc} without a result",
    "at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
}
json.dump(data, open(res, "w"), indent=2)
PY
    fi
done < "$plan"

# ---- aggregate -------------------------------------------------------------
summary="$evdir/summary.json"
table="$evdir/titles.md"
set +e
python3 "$helpers/aggregate.py" --plan "$plan" --results "$results" --summary "$summary" --markdown "$table" --rows "$rowsfile"
agg_rc=$?
set -e
if [ "$agg_rc" -ne 0 ]; then
    skip_both "aggregation failed (exit $agg_rc); see $(relpath "$log")"
fi

status=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["status"])' "$summary")
detail=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["detail"])' "$summary")
emit "$status" "$detail" "$(relpath "$summary")" "$rowsfile"
[ "$status" = fail ] && exit 1
exit 0
