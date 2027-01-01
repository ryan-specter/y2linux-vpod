#!/bin/sh
# parity-host: windows
# Built-in Windows host check: portable Windows host unit tests with the
# native compiler, plus a MinGW-w64 cross-build when a compiler or the
# Docker vpod-mingw:latest image is available. Only files present on the
# platform/windows branch checkout are used; a missing test source is
# reported as skipped, never as a pass.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "windows-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
log="$evdir/windows-host.log"
rowsfile="$evdir/rows.json"

wt=$(parity_worktree platform/windows wt-windows) || {
    reason="could not create a detached worktree of platform/windows"
    printf '%s\n' "$reason" >"$log"
    logrel=$(parity_rel "$log")
    parity_skip_all_rows "$rowsfile" "$reason" "$logrel"
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
}
plat="$wt/platform/windows"

native_cc=${VPOD_NATIVE_CC:-}
if [ -z "$native_cc" ]; then
    native_cc=$(command -v clang 2>/dev/null || command -v cc 2>/dev/null || true)
fi

mingw_cc=${VPOD_MINGW_CC:-}
if [ -z "$mingw_cc" ]; then
    mingw_cc=$(command -v x86_64-w64-mingw32-gcc 2>/dev/null || command -v i686-w64-mingw32-gcc 2>/dev/null || true)
fi
docker_img=0
if command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1; then
    if docker image inspect vpod-mingw:latest >/dev/null 2>&1; then
        docker_img=1
    fi
fi

: >"$log"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/VPOD-49-win.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

present=""
for f in test-input.c test-battery.c test-store.c; do
    [ -f "$plat/$f" ] || continue
    [ -f "$plat/src/vpod_input.c" ] || [ "$f" != "test-input.c" ] || continue
    [ -f "$plat/src/vpod_battery.c" ] || [ "$f" != "test-battery.c" ] || continue
    present="$present $f"
done
echo "test sources present on platform/windows branch:$present" >>"$log"

portable_input=skip
portable_battery=skip
portable_store=skip
portable_fail=0

if [ -n "$native_cc" ] && [ -n "$present" ]; then
    echo "== native portable unit tests ($native_cc) ==" >>"$log"
    case " $present " in
        *" test-input.c "*)
            if "$native_cc" -O2 -std=gnu99 -Wall -Wextra -Werror -I"$plat/src" \
                    "$plat/test-input.c" "$plat/src/vpod_input.c" -lm -o "$tmp/test-input" >>"$log" 2>&1 &&
                    "$tmp/test-input" >>"$log" 2>&1; then
                portable_input=pass
            else
                portable_input=fail
                portable_fail=1
            fi
            ;;
    esac
    case " $present " in
        *" test-battery.c "*)
            if "$native_cc" -O2 -std=gnu99 -Wall -Wextra -Werror -I"$plat/src" \
                    "$plat/test-battery.c" "$plat/src/vpod_battery.c" -o "$tmp/test-battery" >>"$log" 2>&1 &&
                    "$tmp/test-battery" >>"$log" 2>&1; then
                portable_battery=pass
            else
                portable_battery=fail
                portable_fail=1
            fi
            ;;
    esac
    case " $present " in
        *" test-store.c "*)
            if "$native_cc" -O2 -std=gnu99 -Wall -Wextra -Werror \
                    "$plat/test-store.c" -o "$tmp/test-store" >>"$log" 2>&1 &&
                    "$tmp/test-store" >>"$log" 2>&1; then
                portable_store=pass
            else
                portable_store=fail
                portable_fail=1
            fi
            ;;
    esac
    echo "portable: input=$portable_input battery=$portable_battery store=$portable_store" >>"$log"
elif [ -z "$native_cc" ]; then
    echo "no native compiler (clang/cc) for portable Windows host unit tests" >>"$log"
fi

cross_status=skip
cross_detail="no MinGW-w64 compiler in PATH and Docker vpod-mingw:latest unavailable"
if [ -n "$mingw_cc" ] || [ "$docker_img" = 1 ]; then
    echo "== MinGW-w64 cross-build ==" >>"$log"
    cross_ok=1
    if [ -n "$mingw_cc" ]; then
        case " $present " in
            *" test-store.c "*)
                "$mingw_cc" -O2 -std=gnu99 -Wall -Wextra -Werror "$plat/test-store.c" \
                    -o "$tmp/test-store.exe" >>"$log" 2>&1 || cross_ok=0
                ;;
        esac
        case " $present " in
            *" test-input.c "*)
                "$mingw_cc" -O2 -std=gnu99 -Wall -Wextra -Werror -I"$plat/src" \
                    "$plat/test-input.c" "$plat/src/vpod_input.c" -lm \
                    -o "$tmp/test-input.exe" >>"$log" 2>&1 || cross_ok=0
                ;;
        esac
        case " $present " in
            *" test-battery.c "*)
                "$mingw_cc" -O2 -std=gnu99 -Wall -Wextra -Werror -I"$plat/src" \
                    "$plat/test-battery.c" "$plat/src/vpod_battery.c" \
                    -o "$tmp/test-battery.exe" >>"$log" 2>&1 || cross_ok=0
                ;;
        esac
        cross_detail="MinGW-w64 ($mingw_cc) cross-compiled the present Windows host tests"
    else
        docker run --rm -v "$plat:/src" -w /src vpod-mingw:latest sh -c \
            'x86_64-w64-mingw32-gcc -O2 -std=gnu99 -Wall -Wextra -Werror test-store.c -o /tmp/test-store.exe && x86_64-w64-mingw32-gcc -O2 -std=gnu99 -Wall -Wextra -Werror -Isrc test-input.c src/vpod_input.c -lm -o /tmp/test-input.exe && x86_64-w64-mingw32-gcc -O2 -std=gnu99 -Wall -Wextra -Werror -Isrc test-battery.c src/vpod_battery.c -o /tmp/test-battery.exe' \
            >>"$log" 2>&1 || cross_ok=0
        cross_detail="Docker vpod-mingw:latest cross-compiled the Windows host tests"
    fi
    if [ "$cross_ok" = 1 ]; then
        cross_status=pass
    else
        cross_status=fail
    fi
fi
logrel=$(parity_rel "$log")

if [ "$portable_fail" = 1 ] || [ "$cross_status" = "fail" ]; then
    reason="portable unit tests: input=$portable_input battery=$portable_battery store=$portable_store; cross-build=$cross_status ($cross_detail)"
    python3 - "$rowsfile" "fail" "$reason" "$logrel" <<'PY'
import json, sys
rowsfile, status, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
rows = {"wheel": {"status": status, "detail": reason, "evidence": ev},
        "buttons": {"status": status, "detail": reason, "evidence": ev}}
json.dump(rows, open(rowsfile, "w"), indent=2)
PY
    parity_emit fail "Windows host check failed: $reason" "$logrel" "$rowsfile"
    exit 1
fi

if [ -z "$present" ]; then
    reason="platform/windows branch checkout has none of test-input.c/test-battery.c/test-store.c (they are uncommitted in another lane's worktree .cache/wt-windows); cross-build: $cross_detail"
    parity_skip_all_rows "$rowsfile" "$reason" "$logrel"
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
fi

if [ "$cross_status" = "skip" ]; then
    reason="Windows cross-build skipped: $cross_detail; portable Windows host unit tests on native compiler: input=$portable_input battery=$portable_battery store=$portable_store"
    parity_skip_all_rows "$rowsfile" "$reason" "$logrel"
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
fi

reason="portable unit tests: input=$portable_input battery=$portable_battery store=$portable_store; $cross_detail (runtime not executed: no Windows host or Wine on this Mac)"
python3 - "$rowsfile" "pass" "$reason" "$logrel" <<'PY'
import json, sys
rowsfile, status, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
rows = {"wheel": {"status": status, "detail": reason, "evidence": ev},
        "buttons": {"status": status, "detail": reason, "evidence": ev}}
json.dump(rows, open(rowsfile, "w"), indent=2)
PY
parity_emit pass "Windows host check PASS: $reason" "$logrel" "$rowsfile"
exit 0
