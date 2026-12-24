#!/bin/sh
# test-arm-disasm: the decode tool decodes what it claims, so a decode quoted
# in a document can be checked instead of trusted.
#
# The three words come from the regions this project's USB work cites: the
# remaining-size helper the driver's transfer engine calls (0x080fd350,
# 0x080fd35c) and the null-object test in front of the command-block parser
# (0x0815615c). They are asserted as text, so a decoder change that alters the
# mnemonics fails here.
set -eu
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$ROOT"

if ! command -v llvm-mc >/dev/null 2>&1; then
    echo "test-arm-disasm: SKIP - llvm-mc is not on PATH"
    exit 0
fi

got=$(tools/arm-disasm 0x080fd350 0x080fd364)
want_mov="0x080fd350: mov r0, #2832"
want_ldr="0x080fd35c: ldr r0, [r0]"
printf '%s\n' "$got" | grep -qxF "$want_mov" ||
    { echo "FAIL: expected '$want_mov'"; printf '%s\n' "$got"; exit 1; }
printf '%s\n' "$got" | grep -qxF "$want_ldr" ||
    { echo "FAIL: expected '$want_ldr'"; printf '%s\n' "$got"; exit 1; }

got=$(tools/arm-disasm 0x0815615c 0x08156164)
printf '%s\n' "$got" | grep -qxF "0x0815615c: cmp r0, #0" ||
    { echo "FAIL: the null-object test did not decode"; printf '%s\n' "$got"; exit 1; }

# An address outside the body is refused, not silently decoded from whatever
# bytes follow the image.
if tools/arm-disasm 0x07ff0000 0x07ff0004 >/dev/null 2>&1; then
    echo "FAIL: an address before the body was decoded"
    exit 1
fi

echo "test-arm-disasm: PASS - llvm-mc decodes the cited words exactly"
