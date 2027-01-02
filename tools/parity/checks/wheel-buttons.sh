#!/bin/sh
# tools/parity/checks/wheel-buttons.sh — emulated click wheel + button input check.
#
# Rows: wheel, buttons. Contract: --host <id> --out <dir>; writes
# <out>/wheel-buttons-<host>.json; exit 0 pass/skip, 1 fail.
#
# What runs, per host:
#   macos         headless Classic runner + RepriseOS guest on a scratch folder
#                 drive, driven through the runner's key byte interface
#                 (docs/PLATFORMS.md): wheel e/q detents, Select, Menu,
#                 Prev/Next, Play/Pause, volume V/N, hold L/U, touch T/&,
#                 absolute @xx bursts and a Menu-held + Play chord. Every
#                 assertion pairs captured PNG frames with the runner's
#                 WHEEL_TRACE packet log (tools/parity/checks/wheel-buttons/
#                 macos_runner.py).
#   linux         platform/linux detached worktree: `make test` (vpod-host
#                 --self-test in both themes + store): host-side input model
#                 (absolute capacitive wheel 0/30/60/90, trackpad virtual
#                 wheel, tap select, sector press, quick menu).
#   windows       platform/windows detached worktree: portable vpod_input.c
#                 unit test (test-input.c) with the native compiler; MinGW-w64
#                 cross-compile of test-input.exe when a MinGW compiler or the
#                 Docker vpod-mingw:latest image is available (not executed: no
#                 Windows/Wine on this Mac).
#   android       platform/android detached worktree: javac VpodWheelInputTest
#                 (display-only capacitive wheel model). No host button test.
#   ios           platform/ios detached worktree: test-ios-model.sh host Swift
#                 self-test (wheel @xx, touch holds/combos/pressure/chords; no
#                 simulator boot on this Mac).
#   iridium-y2    emulated key bytes into the live player's keys.fifo with a
#                 panel frame diff, only when Y2 SSH answers; otherwise skip.
#                 Hardware wheel passthrough is hw-wheel-buttons.sh (D0).
#   y2reborn-sdk, y1  skip: hardware/SDK targets with no emulated-input runtime
#                 on this Mac (hw-wheel-buttons.sh covers their host adapters).
#
# Scratch: builds/caches stay in VPOD_OUT_DIR; detached worktrees live under
# VPOD_WHEEL_BUTTONS_WORK_ROOT (default ~/.capy/work/VPOD-52). Nothing in a
# shared tree or another lane's checkout is modified.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=${VPOD_PARITY_ROOT:-$(CDPATH= cd -- "$here/../../.." && pwd)}
check=wheel-buttons
helpers="$here/wheel-buttons"

host=""
out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --host)
            [ $# -ge 2 ] || { echo "wheel-buttons: --host needs a value" >&2; exit 2; }
            host=$2
            shift 2
            ;;
        --host=*) host=${1#*=}; shift ;;
        --out)
            [ $# -ge 2 ] || { echo "wheel-buttons: --out needs a value" >&2; exit 2; }
            out=$2
            shift 2
            ;;
        --out=*) out=${1#*=}; shift ;;
        *)
            echo "wheel-buttons: unknown argument: $1" >&2
            exit 2
            ;;
    esac
done
[ -n "$host" ] && [ -n "$out" ] || { echo "wheel-buttons: --host and --out are required" >&2; exit 2; }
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

write_rows() {
    # write_rows WHEEL_STATUS WHEEL_DETAIL BUTTONS_STATUS BUTTONS_DETAIL EVIDENCE
    python3 - "$rowsfile" "$1" "$2" "$3" "$4" "$5" <<'PY'
import json, sys
rowsfile, ws, wd, bs, bd, ev = sys.argv[1:7]
json.dump({"wheel": {"status": ws, "detail": wd, "evidence": ev},
           "buttons": {"status": bs, "detail": bd, "evidence": ev}},
          open(rowsfile, "w"), indent=2)
PY
}

emit_result() {
    # emit_result STATUS DETAIL EVIDENCE ROWSFILE
    python3 - "$out" "$check" "$host" "$1" "$2" "$3" "$4" <<'PY'
import datetime, json, os, sys
out, check, host, status, detail, evidence, rowsfile = sys.argv[1:8]
rows = None
if rowsfile and os.path.isfile(rowsfile):
    rows = json.load(open(rowsfile))
data = {
    "check": check,
    "host": host,
    "status": status,
    "detail": detail,
    "evidence": evidence,
    "at": datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z"),
}
if rows is not None:
    data["rows"] = rows
path = os.path.join(out, f"{check}-{host}.json")
tmp = path + ".tmp"
with open(tmp, "w") as f:
    json.dump(data, f, indent=2, ensure_ascii=False)
    f.write("\n")
os.replace(tmp, path)
PY
}

skip_host() {
    reason=$1
    printf '%s\n' "$reason" >>"$log"
    lr=$(relpath "$log")
    write_rows skip "$reason" skip "$reason" "$lr"
    emit_result skip "$reason" "$lr" "$rowsfile"
    echo "$check ($host): skip - $reason"
    exit 0
}

fail_host() {
    reason=$1
    wd=${2:-$reason}
    bd=${3:-$reason}
    lr=$(relpath "$log")
    write_rows fail "$wd" fail "$bd" "$lr"
    emit_result fail "$reason" "$lr" "$rowsfile"
    echo "$check ($host): fail - $reason"
    exit 1
}

work_root=${VPOD_WHEEL_BUTTONS_WORK_ROOT:-"$HOME/.capy/work/VPOD-52"}

ensure_worktree() {
    # Sparse detached worktree: only platform/<name> is checked out (a full
    # checkout is ~1.2 GB of docs/games per host and fills this Mac's disk).
    name=$1
    wt="$work_root/wt-$name"
    if [ ! -e "$wt/.git" ]; then
        mkdir -p "$work_root"
        git -C "$root" worktree add --detach --no-checkout "$wt" "platform/$name" >>"$log" 2>&1 || return 1
        git -C "$wt" sparse-checkout init --cone >>"$log" 2>&1 || true
        git -C "$wt" checkout >>"$log" 2>&1 || return 1
    fi
    git -C "$wt" sparse-checkout set "platform/$name" "firmware/runner" >>"$log" 2>&1 || true
    printf '%s\n' "$wt"
}

case "$host" in
    macos)
        : >"$log"
        if [ ! -f "$helpers/macos_runner.py" ]; then
            fail_host "helper missing: $helpers/macos_runner.py"
        fi
        if python3 "$helpers/macos_runner.py" --root "$root" --out "$out" --evdir "$evdir" >>"$log" 2>&1; then
            rc=0
        else
            rc=$?
        fi
        if [ ! -f "$out/$check-$host.json" ]; then
            tail=$(tail -n 5 "$log" | tr '\n' ' ')
            fail_host "macOS runner helper exited $rc without writing result JSON: $tail"
        fi
        exit "$rc"
        ;;
    linux)
        : >"$log"
        wt=$(ensure_worktree linux) || skip_host "could not create a detached worktree of platform/linux under $work_root (branch platform/linux missing?)"
        plat="$wt/platform/linux"
        [ -f "$plat/Makefile" ] || skip_host "platform/linux worktree has no Makefile at $plat"
        if ( cd "$plat" && make test ) >>"$log" 2>&1; then rc=0; else rc=$?; fi
        lr=$(relpath "$log")
        if [ "$rc" -eq 0 ] && grep -q "vpod-host self-test: PASS" "$log"; then
            detail="platform/linux make test PASS (vpod-host --self-test x4: light, dark, dark theme, store): host-side input model — absolute capacitive wheel positions 0/30/60/90, trackpad virtual wheel, tap select, sector press, quick menu, hold switch"
            write_rows pass "$detail" pass "$detail" "$lr"
            emit_result pass "$detail" "$lr" "$rowsfile"
            echo "$check ($host): pass - $detail"
            exit 0
        fi
        tail=$(tail -n 3 "$log" | tr '\n' ' ')
        fail_host "platform/linux make test failed (exit $rc): $tail"
        ;;
    windows)
        : >"$log"
        wt=$(ensure_worktree windows) || skip_host "could not create a detached worktree of platform/windows under $work_root (branch platform/windows missing?)"
        plat="$wt/platform/windows"
        if [ ! -f "$plat/test-input.c" ] || [ ! -f "$plat/src/vpod_input.c" ]; then
            skip_host "platform/windows worktree has no test-input.c / src/vpod_input.c"
        fi
        native_cc=${VPOD_NATIVE_CC:-}
        if [ -z "$native_cc" ]; then
            native_cc=$(command -v clang 2>/dev/null || command -v cc 2>/dev/null || true)
        fi
        [ -n "$native_cc" ] || skip_host "no native C compiler (clang/cc) for the portable Windows input test"
        tmp=$(mktemp -d "${TMPDIR:-/tmp}/VPOD-52-win.XXXXXX")
        trap 'rm -rf "$tmp"' EXIT
        portable=0
        echo "== portable test-input.c ($native_cc) ==" >>"$log"
        if "$native_cc" -O2 -std=gnu99 -Wall -Wextra -Werror -I"$plat/src" \
                "$plat/test-input.c" "$plat/src/vpod_input.c" -lm -o "$tmp/test-input" >>"$log" 2>&1 &&
                "$tmp/test-input" >>"$log" 2>&1; then
            portable=1
        fi
        if [ "$portable" != 1 ]; then
            tail=$(tail -n 4 "$log" | tr '\n' ' ')
            fail_host "Windows portable input test failed: $tail"
        fi
        # MinGW-w64 cross-compile of the input test when available.
        mingw_cc=${VPOD_MINGW_CC:-}
        if [ -z "$mingw_cc" ]; then
            mingw_cc=$(command -v x86_64-w64-mingw32-gcc 2>/dev/null || command -v i686-w64-mingw32-gcc 2>/dev/null || true)
        fi
        cross="unavailable"
        cross_detail="MinGW-w64 cross-compiler not in PATH and Docker vpod-mingw:latest unavailable"
        MINGW_FLAGS="-O2 -std=gnu99 -Wall -Wextra -Werror -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -D_CRT_SECURE_NO_WARNINGS -Isrc"
        if [ -n "$mingw_cc" ]; then
            echo "== MinGW-w64 cross-compile ($mingw_cc) ==" >>"$log"
            if "$mingw_cc" $MINGW_FLAGS "$plat/test-input.c" "$plat/src/vpod_input.c" -lm -o "$tmp/test-input.exe" >>"$log" 2>&1; then
                cross=pass
                cross_detail="MinGW-w64 ($mingw_cc) cross-compiled test-input.exe (not executed: no Windows/Wine on this Mac)"
            else
                cross=fail
                cross_detail="MinGW-w64 ($mingw_cc) cross-compile of test-input.exe failed"
            fi
        elif command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1 &&
                docker image inspect vpod-mingw:latest >/dev/null 2>&1; then
            echo "== MinGW-w64 cross-compile (Docker vpod-mingw:latest) ==" >>"$log"
            if docker run --rm -v "$plat:/src" -w /src vpod-mingw:latest sh -c '
set -e
x86_64-w64-mingw32-gcc -O2 -std=gnu99 -Wall -Wextra -Werror -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -D_CRT_SECURE_NO_WARNINGS -Isrc test-input.c src/vpod_input.c -lm -o /tmp/test-input.exe
echo "cross-compiled test-input.exe"
' >>"$log" 2>&1; then
                cross=pass
                cross_detail="Docker vpod-mingw:latest cross-compiled test-input.exe (not executed: no Windows/Wine on this Mac)"
            else
                cross=fail
                cross_detail="Docker vpod-mingw:latest cross-compile of test-input.exe failed"
            fi
        fi
        if [ "$cross" = fail ]; then
            fail_host "Windows portable input test PASS but $cross_detail"
        fi
        lr=$(relpath "$log")
        detail="Windows portable input test PASS (native $native_cc, vpod_input.c: wire positions 0..119, trackpad sectors Menu/Next/Play/Prev, hold/tap, toolbar); cross-build: $cross_detail"
        write_rows pass "$detail" pass "$detail" "$lr"
        emit_result pass "$detail" "$lr" "$rowsfile"
        echo "$check ($host): pass - $detail"
        exit 0
        ;;
    android)
        : >"$log"
        jdk=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
        if [ ! -x "$jdk/bin/javac" ]; then
            jdk=$(/usr/libexec/java_home 2>/dev/null || true)
        fi
        if [ -z "$jdk" ] || [ ! -x "$jdk/bin/javac" ]; then
            skip_host "JDK not found (looked at JAVA_HOME and /opt/homebrew/opt/openjdk@17); Android javac host tests cannot run"
        fi
        export JAVA_HOME="$jdk"
        wt=$(ensure_worktree android) || skip_host "could not create a detached worktree of platform/android under $work_root (branch platform/android missing?)"
        plat="$wt/platform/android"
        [ -f "$plat/test-wheel-input.sh" ] || skip_host "platform/android worktree has no test-wheel-input.sh"
        if ( cd "$plat" && sh test-wheel-input.sh ) >>"$log" 2>&1; then rc=0; else rc=$?; fi
        lr=$(relpath "$log")
        if [ "$rc" -eq 0 ] && grep -q "VpodWheelInputTest: all checks passed" "$log"; then
            wdetail="VpodWheelInputTest PASS (javac host test): display-only capacitive wheel model — placement indicator, liftoff/reposition window, relative landing, velocity decay, phase wrap, force rest"
            bdetail="no Android host button test runnable on this Mac (VpodWheelInputTest covers the wheel indicator model only; APK/device input not run)"
            write_rows pass "$wdetail" skip "$bdetail" "$lr"
            emit_result pass "$wdetail; buttons: $bdetail" "$lr" "$rowsfile"
            echo "$check ($host): pass - $wdetail"
            exit 0
        fi
        tail=$(tail -n 4 "$log" | tr '\n' ' ')
        fail_host "Android test-wheel-input.sh failed (exit $rc): $tail"
        ;;
    ios)
        : >"$log"
        if ! command -v xcrun >/dev/null 2>&1 || ! xcrun -sdk iphonesimulator --show-sdk-path >/dev/null 2>&1; then
            skip_host "Xcode / iOS simulator SDK not available (xcrun -sdk iphonesimulator --show-sdk-path failed); iOS host self-test cannot run"
        fi
        wt=$(ensure_worktree ios) || skip_host "could not create a detached worktree of platform/ios under $work_root (branch platform/ios missing?)"
        plat="$wt/platform/ios"
        [ -f "$plat/test-ios-model.sh" ] || skip_host "platform/ios worktree has no test-ios-model.sh"
        if ( cd "$plat" && sh test-ios-model.sh ) >>"$log" 2>&1; then rc=0; else rc=$?; fi
        lr=$(relpath "$log")
        if [ "$rc" -eq 0 ] && grep -q "ios-model-self-test: PASS" "$log"; then
            detail="test-ios-model.sh PASS (host Swift self-test, no simulator booted): capacitive wheel @xx bytes + thumb wiggle, touch holds+combos+haptics, floating 3 s overlay, CarPlay playDown/playUp"
            write_rows pass "$detail" pass "$detail" "$lr"
            emit_result pass "$detail" "$lr" "$rowsfile"
            echo "$check ($host): pass - $detail"
            exit 0
        fi
        tail=$(tail -n 4 "$log" | tr '\n' ' ')
        fail_host "iOS test-ios-model.sh failed (exit $rc): $tail"
        ;;
    iridium-y2)
        : >"$log"
        target=""
        for h in y2pod y2pod-usb; do
            if ssh -o BatchMode=yes -o ConnectTimeout=5 "$h" true >/dev/null 2>&1; then
                target=$h
                break
            fi
        done
        if [ -z "$target" ]; then
            skip_host "Y2 SSH unreachable (y2pod 192.168.1.72, y2pod-usb 10.42.0.1); hardware wheel passthrough is hw-wheel-buttons.sh (D0); emulated-key check needs the live Y2"
        fi
        echo "Y2 reachable via $target; driving one emulated wheel step through keys.fifo" >>"$log"
        SSH="ssh -o BatchMode=yes -o ConnectTimeout=8 $target"
        before=$($SSH 'dd if=/dev/fb0 bs=1920 count=360 2>/dev/null | md5sum | cut -d" " -f1' 2>>"$log" || true)
        $SSH "printf 'e' > /data/podium/run/keys.fifo; sleep 1.2; dd if=/dev/fb0 bs=1920 count=360 2>/dev/null | md5sum | cut -d' ' -f1" >>"$log" 2>&1 || true
        after=$(tail -n 1 "$log" | tr -d ' \r')
        $SSH "printf 'q' > /data/podium/run/keys.fifo" >>"$log" 2>&1 || true
        lr=$(relpath "$log")
        if [ -n "$before" ] && [ -n "$after" ] && [ "$before" != "$after" ]; then
            wdetail="live Y2 ($target): emulated wheel 'e' via keys.fifo changed the panel frame (md5 $before -> $after); restored with 'q'"
            bdetail="live Y2 run: wheel byte only; button bytes not sent to the owner's live player (hardware passthrough is hw-wheel-buttons.sh / D0)"
            write_rows pass "$wdetail" skip "$bdetail" "$lr"
            emit_result pass "$wdetail; buttons: $bdetail" "$lr" "$rowsfile"
            echo "$check ($host): pass - $wdetail"
            exit 0
        fi
        fail_host "live Y2 ($target): wheel 'e' through keys.fifo did not change the panel frame (before=$before after=$after)"
        ;;
    y2reborn-sdk|y1)
        : >"$log"
        skip_host "$host is a hardware/SDK target with no emulated-input runtime on this Mac; hardware wheel passthrough rows are covered by hw-wheel-buttons.sh (D0)"
        ;;
    *)
        : >"$log"
        skip_host "unknown host id '$host'"
        ;;
esac
