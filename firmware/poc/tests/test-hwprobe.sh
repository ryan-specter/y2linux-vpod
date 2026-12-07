#!/bin/sh
# test-hwprobe: the Classic hardware probe's two ends stay in step.
#
# Asserts that the wire constants the extension packs are the ones the host
# tool decodes, that the host tool parses, and that the framing test passes.
# It also builds `hwprobe.rvx` when the unpacked extension SDK and cross
# compiler are present, and says so plainly when they are not: the SDK is a
# build input, not part of the tree.
#
# Reads and builds only; it never touches a device.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
HEADER=$ROOT/tools/classic-hwprobe/hwprobe_proto.h
HOST=$ROOT/tools/classic-probe

fail() { printf 'test-hwprobe: %s\n' "$1" >&2; exit 1; }

[ -r "$HEADER" ] || fail "missing $HEADER"
[ -r "$HOST" ] || fail "missing $HOST"

# The host tool must parse before anything runs it.
python3 -c 'import ast, sys; ast.parse(open(sys.argv[1]).read())' "$HOST" \
    || fail "tools/classic-probe does not parse"

# Magic values, request numbers and the ring size are duplicated by design:
# the extension is freestanding C and the host tool is Python. Compare them.
check_pair() {
    grep -q "$1" "$HEADER" || fail "header lost $2"
    grep -q "$3" "$HOST" || fail "host lost $2"
}
check_pair 'HWPROBE_MAGIC_INFO 0x444F5056u' 'the info magic' 'MAGIC_INFO = 0x444F5056'
check_pair 'HWPROBE_MAGIC_SNAP 0x53505748u' 'the snapshot magic' 'MAGIC_SNAP = 0x53505748'
check_pair 'HWPROBE_MAGIC_TRAC 0x52545748u' 'the trace magic' 'MAGIC_TRAC = 0x52545748'
check_pair 'HWPROBE_REQ_PING       = 0xD0u' 'PING' 'REQ_PING = 0xD0'
check_pair 'HWPROBE_REQ_DRAIN_RING = 0xD3u' 'DRAIN_RING' 'REQ_DRAIN_RING = 0xD3'
grep -q 'HWPROBE_RING_CAP 2048u' "$HEADER" || fail "header ring capacity changed"
# Two events per DRAIN_RING reply is what both sides frame (48 bytes).
grep -q 'max_ev = (req_len >= 48u) ? 2u' "$ROOT/tools/classic-hwprobe/main.c" \
    || fail "the extension no longer returns two events per drain"
grep -q 'EVENT_STRUCT = struct.Struct("<IHHIIII")' "$HOST" \
    || fail "host no longer decodes 24-byte events"
grep -q 'INFO_STRUCT = struct.Struct("<IHHI I I I I I I I I")' "$HOST" \
    || fail "host no longer decodes the 40-byte info record"

if command -v cc >/dev/null 2>&1; then
    make -C "$ROOT/tools/classic-hwprobe" check >/dev/null 2>&1 \
        || fail "make check failed"
else
    printf 'test-hwprobe: skip framing test (no host cc)\n'
fi

SDK=$ROOT/firmware/.cache/rvx-sdk
if [ -f "$SDK/core.toml" ] && ls "$ROOT"/firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-gcc >/dev/null 2>&1; then
    make -C "$ROOT/tools/classic-hwprobe" >/dev/null 2>&1 \
        || fail "the extension did not build"
    [ -s "$ROOT/firmware/.cache/classic/hwprobe.rvx" ] \
        || fail "the build produced no hwprobe.rvx"
else
    printf 'test-hwprobe: skip rvx build (no unpacked SDK or cross compiler)\n'
fi

printf 'test-hwprobe: ok\n'
