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
grep -q 'TRAC_HDR_V2_STRUCT = struct.Struct("<IHHIIIII")' "$HOST" \
    || fail "host trace segment header is not 28 bytes"
grep -q '10: "DRAW"' "$HOST" || fail "host lost the DRAW event"
grep -q 'HWPROBE_TRACE_SEGS 8u' "$HEADER" || fail "header segment count changed"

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

# Rotating segments: two v2 files with a gap, decoded in sequence order.
import argparse
import pathlib
import tempfile

with tempfile.TemporaryDirectory() as td:
    root = pathlib.Path(td)
    src = root / "mnt/Reprise/Data/Extensions/hwprobe"
    src.mkdir(parents=True)
    ev1 = struct.pack("<IHHIIII", 100, 10, 1, 0x111, 2, 3, 4)
    ev2 = struct.pack("<IHHIIII", 101, 1, 0, 5, 6, 7, 8)
    h10 = struct.pack("<IHHIIIII", 0x52545748, 2, 0, 111, 2, 3, 10, 100)
    (src / "trace.0.bin").write_bytes(h10 + ev1 + ev2)
    ev3 = struct.pack("<IHHIIII", 200, 10, 1, 9, 9, 9, 9)
    h12 = struct.pack("<IHHIIIII", 0x52545748, 2, 0, 222, 1, 5, 12, 200)
    (src / "trace.2.bin").write_bytes(h12 + ev3)
    segs, gaps = mod.load_trace_segments(src)
    assert [s["seq"] for s in segs] == [10, 12], segs
    assert gaps == [(11, 11)], gaps
    assert len(segs[0]["events"]) == 2 and segs[0]["events"][0]["kind"] == "DRAW"
    out = root / "out"
    import contextlib
    import io
    printed = io.StringIO()
    with contextlib.redirect_stdout(printed):
        assert mod.cmd_pull(argparse.Namespace(mount=str(root / "mnt"), out=str(out))) == 0
    assert len((out / "trace.jsonl").read_text().splitlines()) == 3
    assert "dropped=5" in printed.getvalue(), printed.getvalue()
    assert "first=10" in printed.getvalue(), printed.getvalue()

    # A legacy v1 header still decodes, and a truncated segment is flagged.
    v1 = struct.pack("<IHHIII", 0x52545748, 1, 0, 50, 1, 0) + ev1
    legacy = mod.decode_trace_segment(v1, "legacy")
    assert legacy["version"] == 1 and len(legacy["events"]) == 1
    short_body = struct.pack("<IHHIIIII", 0x52545748, 2, 0, 60, 2, 0, 20, 0) + ev1
    trunc = mod.decode_trace_segment(short_body, "trunc")
    assert trunc["truncated"] is True and len(trunc["events"]) == 1

    # A directory fsync that FAT32 refuses must not report a failed install.
    import os
    from unittest import mock
    src_ok = root / "ok.rvx"
    src_ok.write_bytes(b"ok")
    dst_ok = root / "ok-installed.rvx"
    dst_ok.write_bytes(b"old")
    real_fsync = os.fsync
    calls = {"n": 0}
    def fsync_then_fail(fd):
        calls["n"] += 1
        if calls["n"] >= 2:
            raise OSError(22, "EINVAL")
        return real_fsync(fd)
    with mock.patch("os.fsync", fsync_then_fail):
        mod.install_extension(src_ok, dst_ok, mod.sha256_file(src_ok))
    assert dst_ok.read_bytes() == b"ok"

    # A v2 header cut before its seq/first_ts is an error, not struct.error.
    short_v2 = struct.pack("<IHHIIII", 0x52545748, 2, 0, 0, 0, 0, 0)
    try:
        mod.decode_trace_segment(short_v2, "short-v2")
    except RuntimeError as error:
        assert "short v2" in str(error), error
    else:
        raise AssertionError("short v2 header was accepted")

    # A failed install must leave the old extension in place and no .new file.
    src_bad = root / "bad.rvx"
    src_bad.write_bytes(b"new")
    dst_bad = root / "hwprobe.rvx"
    dst_bad.write_bytes(b"old")
    try:
        mod.install_extension(src_bad, dst_bad, "00" * 32)
    except RuntimeError:
        pass
    else:
        raise AssertionError("bad hash install was accepted")
    assert dst_bad.read_bytes() == b"old"
    assert not (root / "hwprobe.rvx.new").exists()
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

# The file-driven charge-only switch and the installer work on any mounted
# volume, so exercise both against a synthetic one; the device is not needed
# for the copy or the mode file, only for the live USB paths.
TESTMNT=$(mktemp -d)
trap 'rm -rf "$TESTMNT"' EXIT
mkdir -p "$TESTMNT/mnt/Reprise"
python3 "$HOST" mode charge-only --mount "$TESTMNT/mnt" >"$TESTMNT/mode.out" 2>&1 \
    || { cat "$TESTMNT/mode.out" >&2; fail "mode charge-only failed"; }
[ "$(cat "$TESTMNT/mnt/Reprise/Data/Extensions/hwprobe/mode.txt")" = "charge-only" ] \
    || fail "mode.txt is not charge-only"
python3 "$HOST" mode normal --mount "$TESTMNT/mnt" >/dev/null 2>&1 \
    || fail "mode normal failed"
[ "$(cat "$TESTMNT/mnt/Reprise/Data/Extensions/hwprobe/mode.txt")" = "msc" ] \
    || fail "mode.txt is not msc"
python3 "$HOST" install --mount "$TESTMNT/mnt" --reboot >"$TESTMNT/install.out" 2>&1 \
    || { cat "$TESTMNT/install.out" >&2; fail "install failed"; }
cmp "$ROOT/firmware/.cache/classic/hwprobe.rvx" \
    "$TESTMNT/mnt/Reprise/Extensions/hwprobe.rvx" \
    || fail "installed rvx differs from the built artifact"
[ -f "$TESTMNT/mnt/iPod_Control/Device/RepriseReboot1.req" ] \
    || fail "install --reboot wrote no reboot request"
printf 'test-hwprobe: mount install/mode PASS\n'

printf 'test-hwprobe: ok\n'
