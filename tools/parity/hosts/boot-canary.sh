#!/bin/sh
# parity-host: macos
# Boot canary: builds the headless Classic runner from the integration tree
# (working tree) and from the pushed platform/macos and platform/linux tips,
# boots each to first frame(s) and fails on a guest panic or a missing frame.
# iOS boot is covered by ios-host's test-ios-boot (in-process runner boot);
# Windows/Android/Y2/Y1 need their own host or device and are not run here.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "boot-canary" "$@"
export PATH="/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:$PATH"

evdir="$PARITY_EVIDENCE_DIR"
rowsfile="$evdir/rows.json"
summary="$evdir/summary.log"
: >"$summary"

if [ "$QUICK" = 1 ] || [ "$NO_BUILD" = 1 ]; then
    reason="boot-canary builds the headless runner (skipped in --quick/--no-build)"
    printf '%s\n' "$reason" >>"$summary"
    srel=$(parity_rel "$summary")
    python3 - "$rowsfile" "$reason" "$srel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
json.dump({"boot": {"status": "skip", "detail": reason, "evidence": ev}}, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
fi

srel=$(parity_rel "$summary")

skip_check() {
    reason=$1
    printf '%s\n' "$reason" >>"$summary"
    python3 - "$rowsfile" "$reason" "$srel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
json.dump({"boot": {"status": "skip", "detail": reason, "evidence": ev}}, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
}

body="$PARITY_ROOT/firmware/guest/classic-2.0.5/reprise.bin"
firmware="$PARITY_ROOT/firmware/.cache/classic/qemu/Firmware-38.9.0.5"
if [ ! -f "$body" ]; then
    skip_check "boot-canary needs the Classic guest body $body"
fi
if [ ! -f "$firmware" ]; then
    skip_check "boot-canary needs the Classic firmware partition image $firmware"
fi
if ! command -v mkfs.fat >/dev/null 2>&1; then
    skip_check "boot-canary needs mkfs.fat (dosfstools) to build the firmware disk"
fi

scratch="${VPOD_OUT_DIR:-/tmp/VPOD-49-boot-canary}/boot-canary"
rm -rf "$scratch"
mkdir -p "$scratch"
disk="$scratch/disk.img"
if ! python3 "$PARITY_ROOT/tools/make-firmware-disk.py" "$disk" --minimal-data \
        --rvx "$PARITY_ROOT/firmware/guest/classic-2.0.5/extensions" \
        >"$evdir/disk.log" 2>&1; then
    skip_check "make-firmware-disk.py failed; see $(parity_rel "$evdir/disk.log")"
fi

SRCS_BASE="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c \
dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c jobs.c \
machine.c main.c media.c privtrap.c pv.c rb_root.c s5l8702.c uartc.c \
usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c vpu.c"
CC=${VPOD_BOOT_CC:-cc}
BOOT_TIMEOUT=${VPOD_PARITY_BOOT_TIMEOUT:-60}
tips="$scratch/tips.tsv"
: >"$tips"

record_tip() {
    # record_tip NAME TIP STATUS DETAIL
    name=$1
    tip=$2
    status=$3
    detail=$(printf '%s' "$4" | tr '\t\n\r' '   ' | cut -c1-300)
    printf '%s\t%s\t%s\t%s\n' "$name" "$tip" "$status" "$detail" >>"$tips"
    printf '%s (%s): %s - %s\n' "$name" "$tip" "$status" "$detail" >>"$summary"
}

build_runner() {
    # build_runner SRCDIR OUTDIR BRIDGE -> rc in $?; log at OUTDIR/build.log
    _src=$1
    _out=$2
    _bridge=$3
    mkdir -p "$_out"
    if [ ! -d "$_src" ]; then
        printf 'missing source directory %s\n' "$_src" >"$_out/build.log"
        return 1
    fi
    (
        cd "$_src" &&
        # shellcheck disable=SC2086
        "$CC" -O3 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. $SRCS_BASE "$_bridge" -lpthread -lm \
            -o "$_out/runner-host"
    ) >"$_out/build.log" 2>&1
}

first_error() {
    grep -m1 -E 'error:|fatal error:|FAIL' "$1" 2>/dev/null || tail -n 1 "$1" 2>/dev/null || true
}

is_linux_only_error() {
    grep -qE 'asm/ioctl\.h|linux/|sys/epoll|sched_setaffinity|CPU_SET|RLIMIT_NICE|__NR_|sys/sysmacros' "$1" 2>/dev/null
}

boot_runner() {
    # boot_runner RUNNER OUTDIR -> prints status|detail
    _runner=$1
    _bdir=$2
    mkdir -p "$_bdir"
    _fifo="$_bdir/frames.fifo"
    rm -f "$_fifo"
    "$PARITY_ROOT/tools/frame-capture" read "$_fifo" --frames 2 --timeout "$BOOT_TIMEOUT" \
        --min-colors 64 --out "$_bdir/frames" --json "$_bdir/frames.json" \
        >"$_bdir/capture.log" 2>&1 &
    _cap=$!
    sleep 0.5
    RUNNER_TMP="$_bdir/" VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
        VPOD_USB_VBUS="${VPOD_USB_VBUS:-1}" VPOD_MAX_INSNS=2000000000 \
        "$_runner" "$body" "$disk" >"$_bdir/runner.log" 2>&1 &
    _rpid=$!
    _waited=0
    while kill -0 "$_cap" 2>/dev/null; do
        sleep 1
        _waited=$((_waited + 1))
        if [ "$_waited" -ge $((BOOT_TIMEOUT + 15)) ]; then
            break
        fi
    done
    if kill -0 "$_cap" 2>/dev/null; then
        kill "$_cap" 2>/dev/null || true
    fi
    wait "$_cap" 2>/dev/null
    _cap_status=$?
    if kill -0 "$_rpid" 2>/dev/null; then
        kill "$_rpid" 2>/dev/null || true
        sleep 1
        kill -9 "$_rpid" 2>/dev/null || true
    fi
    wait "$_rpid" 2>/dev/null || true

    _panic=$(grep -m1 -iE 'panic|data abort|prefetch abort|undefined instruction|abort mode|kernel panic' "$_bdir/runner.log" 2>/dev/null || true)
    if [ -n "$_panic" ]; then
        printf 'fail|guest panic: %s\n' "$(printf '%s' "$_panic" | cut -c1-220)"
        return 0
    fi
    if [ "$_cap_status" -ne 0 ]; then
        _tail=$(tail -n 1 "$_bdir/runner.log" 2>/dev/null | cut -c1-160)
        printf 'fail|no UI frame within %ss (capture exit %s); runner tail: %s\n' "$BOOT_TIMEOUT" "$_cap_status" "$_tail"
        return 0
    fi
    _colours=$(sed -n 's/.*"min_colours": \([0-9]*\).*/\1/p' "$_bdir/frames.json" 2>/dev/null | head -1)
    printf 'pass|2 frames >=64 colours (min_colours %s), no panic in runner log\n' "${_colours:-?}"
}

run_tip() {
    # run_tip NAME KIND (worktree|ref) REF
    name=$1
    kind=$2
    ref=$3
    dir="$scratch/$name"
    mkdir -p "$dir"
    if [ "$kind" = worktree ]; then
        sha=$(git -C "$PARITY_ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)
        dirty=""
        if [ -n "$(git -C "$PARITY_ROOT" status --porcelain -- firmware/runner 2>/dev/null)" ]; then
            dirty="+dirty"
        fi
        tip="master@${sha}${dirty}"
        master_bridge=usb_bridge_stub.c
        master_note=""
        if [ ! -f "$PARITY_ROOT/firmware/runner/usb_bridge_stub.c" ]; then
            master_bridge=usb_bridge.c
            master_note="no usb_bridge_stub.c in the integration tree; "
        fi
        if ! build_runner "$PARITY_ROOT/firmware/runner" "$dir" "$master_bridge"; then
            record_tip "$name" "$tip" fail "compile (${master_note}bridge $master_bridge): $(first_error "$dir/build.log")"
            return 0
        fi
    else
        resolved=""
        for candidate in "$ref" "origin/$ref"; do
            if git -C "$PARITY_ROOT" rev-parse --verify --quiet "$candidate" >/dev/null 2>&1; then
                resolved=$candidate
                break
            fi
        done
        if [ -z "$resolved" ]; then
            record_tip "$name" "$ref@missing" skip "branch not present in this repository"
            return 0
        fi
        sha=$(git -C "$PARITY_ROOT" rev-parse --short "$resolved")
        tip="$ref@$sha"
        if ! (mkdir -p "$dir/archive" && git -C "$PARITY_ROOT" archive "$resolved" firmware/runner 2>"$dir/archive.log" | tar -x -C "$dir/archive"); then
            record_tip "$name" "$tip" skip "git archive firmware/runner failed: $(first_error "$dir/archive.log")"
            return 0
        fi
        if [ "$name" = platform-linux ]; then
            bridge=usb_bridge.c
        else
            bridge=usb_bridge_stub.c
        fi
        if ! build_runner "$dir/archive/firmware/runner" "$dir" "$bridge"; then
            err=$(first_error "$dir/build.log")
            if [ "$name" = platform-linux ] && is_linux_only_error "$dir/build.log"; then
                record_tip "$name" "$tip" skip "not host-buildable on macOS: $err"
            else
                record_tip "$name" "$tip" fail "compile: $err"
            fi
            return 0
        fi
    fi
    res=$(boot_runner "$dir/runner-host" "$dir/boot")
    status=${res%%|*}
    detail=${res#*|}
    record_tip "$name" "$tip" "$status" "$detail"
}

run_tip master worktree ""
run_tip platform-macos ref platform/macos
run_tip platform-linux ref platform/linux

python3 - "$rowsfile" "$tips" "$srel" <<'PY'
import json, sys
rowsfile, tipsfile, ev = sys.argv[1], sys.argv[2], sys.argv[3]
tips = []
for line in open(tipsfile, encoding="utf-8", errors="replace").read().splitlines():
    if not line.strip():
        continue
    name, tip, status, detail = (line.split("\t", 3) + ["", "", "", ""])[:4]
    tips.append({"name": name, "tip": tip, "status": status, "detail": detail})

required = {"master", "platform-macos"}
fails = [t for t in tips if t["status"] == "fail"]
master = next((t for t in tips if t["name"] == "master"), None)
if fails:
    status = "fail"
elif master is not None and master["status"] == "pass":
    status = "pass"
else:
    status = "skip"
detail = "; ".join(f"{t['name']} ({t['tip']}): {t['status']} - {t['detail']}" for t in tips)
detail += "; not booted here: android/windows/iridium-y2/y2reborn-sdk/y1 need their host or device, ios boot is in ios-host"
json.dump({"boot": {"status": status, "detail": detail[:900], "evidence": ev}}, open(rowsfile, "w"), indent=2)
PY

overall=$(python3 - "$tips" <<'PY'
import sys
tips = []
for line in open(sys.argv[1], encoding="utf-8", errors="replace").read().splitlines():
    if not line.strip():
        continue
    name, tip, status, detail = (line.split("\t", 3) + ["", "", "", ""])[:4]
    tips.append((name, tip, status, detail))
fails = [t for t in tips if t[2] == "fail"]
master = next((t for t in tips if t[0] == "master"), None)
if fails:
    print("fail")
elif master is not None and master[2] == "pass":
    print("pass")
else:
    print("skip")
PY
)
detail=$(python3 - "$tips" <<'PY'
import sys
out = []
for line in open(sys.argv[1], encoding="utf-8", errors="replace").read().splitlines():
    if not line.strip():
        continue
    name, tip, status, detail = (line.split("\t", 3) + ["", "", "", ""])[:4]
    out.append(f"{name} ({tip}): {status} - {detail}")
print("; ".join(out)[:600])
PY
)

if [ "$overall" = pass ]; then
    parity_emit pass "boot-canary PASS: $detail" "$srel" "$rowsfile"
    exit 0
fi
if [ "$overall" = skip ]; then
    parity_emit skip "boot-canary skipped: $detail" "$srel" "$rowsfile"
    exit 0
fi
parity_emit fail "boot-canary FAIL: $detail" "$srel" "$rowsfile"
exit 1
