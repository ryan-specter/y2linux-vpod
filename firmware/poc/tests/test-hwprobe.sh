#!/bin/sh
# test-hwprobe: the Classic hardware probe's two ends stay in step.
#
# Asserts that the wire constants the extension packs are the ones the host
# tool decodes, that the host decoders round-trip a synthetic capture, and that
# the framing test passes. It also builds `hwprobe.rvx` when the unpacked
# extension SDK and cross compiler are present, and says so plainly when they
# are not: the SDK is a build input, not part of the tree.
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

# Magic values, request numbers, control verbs and record sizes are duplicated
# by design: the extension is freestanding C and the host tool is Python.
check_pair() {
    grep -Eq "$1" "$HEADER" || fail "header lost $2"
    grep -Eq "$3" "$HOST" || fail "host lost $2"
}
check_pair 'HWPROBE_MAGIC_INFO[[:space:]]+0x444F5056u' 'the info magic' 'MAGIC_INFO = 0x444F5056'
check_pair 'HWPROBE_MAGIC_SNAP[[:space:]]+0x53505748u' 'the snapshot magic' 'MAGIC_SNAP = 0x53505748'
check_pair 'HWPROBE_MAGIC_TRAC[[:space:]]+0x52545748u' 'the trace magic' 'MAGIC_TRAC = 0x52545748'
check_pair 'HWPROBE_REQ_PING[[:space:]]*=[[:space:]]*0xD0u' 'PING' 'REQ_PING = 0xD0'
check_pair 'HWPROBE_REQ_SET_ADDR[[:space:]]*=[[:space:]]*0xD1u' 'SET_ADDR' 'REQ_SET_ADDR = 0xD1'
check_pair 'HWPROBE_REQ_PEEK[[:space:]]*=[[:space:]]*0xD2u' 'PEEK' 'REQ_PEEK = 0xD2'
check_pair 'HWPROBE_REQ_DRAIN_RING[[:space:]]*=[[:space:]]*0xD3u' 'DRAIN_RING' 'REQ_DRAIN_RING = 0xD3'
check_pair 'HWPROBE_REQ_CONTROL[[:space:]]*=[[:space:]]*0xD4u' 'CONTROL' 'REQ_CONTROL = 0xD4'
check_pair 'HWPROBE_CTL_CHARGE_ONLY[[:space:]]*=[[:space:]]*4u' 'charge-only control' 'CTL_CHARGE_ONLY = 4'
check_pair 'HWPROBE_CTL_FLUSH_DISK[[:space:]]*=[[:space:]]*5u' 'flush control' 'CTL_FLUSH_DISK = 5'
grep -q 'HWPROBE_RING_CAP 2048u' "$HEADER" || fail "header ring capacity changed"
# Two events per DRAIN_RING reply is what both sides frame (48 bytes).
grep -q 'max_ev = (req_len >= 48u) ? 2u' "$ROOT/tools/classic-hwprobe/main.c" \
    || fail "the extension no longer returns two events per drain"
grep -q 'EVENT_STRUCT = struct.Struct("<IHHIIII")' "$HOST" \
    || fail "host no longer decodes 24-byte events"
grep -q 'INFO_STRUCT = struct.Struct("<IHHIIIIIIIII")' "$HOST" \
    || fail "host info record is not 44 bytes"
grep -q 'SNAP_HDR_STRUCT = struct.Struct("<IHHIIIIIIIII")' "$HOST" \
    || fail "host snapshot header is not 44 bytes"

# Decode a synthetic capture: the exact drift that the header sizes catch in
# C is caught here on the Python side, field by field.
python3 - "$HOST" <<'PY' || fail "host decoders do not round-trip"
import importlib.machinery
import importlib.util
import struct
import sys

loader = importlib.machinery.SourceFileLoader("classic_probe", sys.argv[1])
spec = importlib.util.spec_from_loader(loader.name, loader)
mod = importlib.util.module_from_spec(spec)
loader.exec_module(mod)

info_raw = struct.pack("<IHH" + "I" * 9,
                       0x444F5056, 1, 0, 1234, 5, 1, 0xFF, 0x2203FE00,
                       0x08000000, 44, 2, 0)
info = mod.parse_info(info_raw)
assert info["proto_ver"] == 1
assert info["ring_used"] == 5 and info["ring_dropped"] == 1
assert info["peek_addr"] == 0x2203FE00
assert info["snap_addr"] == 0x08000000 and info["snap_bytes"] == 44
assert info["snap_count"] == 2

hdr_raw = struct.pack("<IHH" + "I" * 9,
                      0x53505748, 1, 1, 99, 0x10, 0x1, 0x2, 0x3, 0, 0, 0, 56)
blk_raw = struct.pack("<II", 0x3C7000B4, 4) + struct.pack("<I", 0x000F4240)
snap = mod.decode_snapshot_bytes(hdr_raw + blk_raw)
assert snap["hwvr"] == "0x00000003"
assert snap["blocks"][0]["base"] == "0x3c7000b4"
assert snap["blocks"][0]["words"] == ["0x000f4240"]

events = mod.decode_events(struct.pack("<IHHIIII", 7, 1, 0, 0, 0, 0, 0))
assert len(events) == 1 and events[0]["kind"] == "USB_SETUP"
print("decode round-trip ok")
PY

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
