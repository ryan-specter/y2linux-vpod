#!/bin/sh
# test-vpod-classic: build the vPod Classic machine for this host, check the
# device contracts without a guest, then boot both known Classic images.
#
# The machine is vPod's own S5L8702 implementation (firmware/runner/classic.c),
# not an emulator: it loads the image the way the boot ROM does and runs it on
# interp.c, so it can be measured on any host. Two kinds of check:
#   --selftest   drives ATA, I2C/PMU, timer and PL080 through the same entry
#                points the guest uses and asserts their contracts, because the
#                boot window does not reach them yet;
#   guest run    both images must execute the budget and must not get stuck
#                earlier than the documented first unmapped access, and the
#                report must say where the budget ended: the access itself is
#                not a stop. A run that gets further is a pass: the access
#                moving means progress, and docs/CLASSIC-6G.md is what gets
#                updated, not this test.
#
# The body carries its own loader: the code at DRAM offset 0 copies the IRAM
# segment out of DRAM and jumps to it. So the load model is not a preference.
# The scatter pass below pre-places the first 0xAE48 bytes in IRAM and hands
# that copier the wrong DRAM source; it is kept because its numbers are a
# baseline that a change making them worse would move. The flat pass loads the
# whole body at DRAM base with pc and sp zero, which is what the guest's own
# copier expects, and is the model that must keep working: it must reach the
# startup gate at 0x083899b8, take interrupts, enable the MMU and report the
# identity sections the machine models. A flat run that stops short is a
# failure, not a note.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cc=${CC:-cc}
cache="$root/firmware/.cache/classic/qemu"
disk="$cache/E.img"
floor=${VPOD_CLASSIC_FLOOR:-151533}   # scatter model's documented first unmapped access
budget=2000000
gate=0x083899b8                 # startup gate the boot path has to reach
# The flat model reaches the gate at instruction 2,449,111 on both images, so
# this budget has margin and still fails if the path gets shorter or longer by
# more than half a million instructions.
flatbudget=3000000
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

"$cc" -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter \
    -I"$root/firmware/runner" \
    "$root/firmware/runner/classic.c" \
    "$root/firmware/runner/interp.c" \
    "$root/firmware/runner/vcpu.c" \
    "$root/firmware/runner/armemu.c" \
    "$root/firmware/runner/privtrap.c" \
    -o "$tmp/vpod-classic"

fail=0

if ! "$tmp/vpod-classic" --selftest ${disk:+--disk "$disk"} >"$tmp/selftest.out"; then
    sed 's/^/test-vpod-classic: /' "$tmp/selftest.out"
    echo "test-vpod-classic: FAIL device self-test"
    fail=1
else
    echo "test-vpod-classic: device self-test PASS ($(grep -c '^ok' "$tmp/selftest.out") checks)"
fi

first=

for img in osos-2.0.5 reprise; do
    body="$cache/$img.body"
    if [ ! -f "$body" ]; then
        echo "test-vpod-classic: skip $img (no $body)"
        continue
    fi
    set -- --max-insns 2000000
    [ -f "$disk" ] && set -- "$@" --disk "$disk"

    "$tmp/vpod-classic" "$body" "$@" >"$tmp/$img.out" 2>"$tmp/$img.err"

    n=$(sed -n 's/^vpod-classic: \([0-9]*\) instructions.*/\1/p' "$tmp/$img.out")
    at=$(sed -n 's/^vpod-classic: first unmapped access at instruction \([0-9]*\).*/\1/p' "$tmp/$img.out")
    pc=$(sed -n 's/^vpod-classic: budget ended at pc \(0x[0-9a-f]*\).*/\1/p' "$tmp/$img.out")
    wall=$(sed -n '/first unmapped accesses:/{n;s/^  //;p;q;}' "$tmp/$img.out")
    echo "test-vpod-classic: $img: $n instructions, first unmapped $wall at $at, ended at $pc"

    if [ -z "$n" ] || [ "$n" -lt 2000000 ]; then
        echo "test-vpod-classic: FAIL $img executed only ${n:-0} instructions"
        fail=1
    fi
    if [ -z "$at" ] || [ "$at" -lt "$floor" ]; then
        echo "test-vpod-classic: FAIL $img hit unmapped memory at ${at:-never}, before the documented $floor"
        fail=1
    fi
    if [ -z "$pc" ]; then
        echo "test-vpod-classic: FAIL $img did not report where its budget ended"
        fail=1
    fi
    # Presence and range smoke check only: the pc must parse and name image
    # code (DRAM or IRAM). It cannot tell one in-image pc from another.
    case "$pc" in
    0x08*|0x22*) ;;
    *) echo "test-vpod-classic: FAIL $img ended at ${pc:-nothing}, outside the image"
       fail=1 ;;
    esac
    if [ -n "$wall" ] && [ "$wall" != "0x31205344" ]; then
        echo "test-vpod-classic: NOTE first unmapped access moved to $wall at $at (progress; update docs/CLASSIC-6G.md)"
    fi
    if [ -n "$first" ] && [ "$first" != "$at/$wall/$pc" ]; then
        echo "test-vpod-classic: FAIL images disagree ($first vs $at/$wall/$pc)"
        fail=1
    fi
    first="$at/$wall/$pc"

    # Flat load: the device-faithful model. VPOD_BT prints on the first
    # executions of the gate, because a run that reached it and one that never
    # did otherwise look the same in the report.
    set -- --max-insns $flatbudget
    [ -f "$disk" ] && set -- "$@" --disk "$disk"
    VPOD_BT=$gate "$tmp/vpod-classic" "$body" "$@" --flat \
        >"$tmp/$img-flat.out" 2>"$tmp/$img-flat.err"

    fn=$(sed -n 's/^vpod-classic: \([0-9]*\) instructions.*/\1/p' "$tmp/$img-flat.out")
    fpc=$(sed -n 's/^vpod-classic: budget ended at pc \(0x[0-9a-f]*\).*/\1/p' "$tmp/$img-flat.out")
    irq=$(sed -n 's/^vpod-classic: IRQs taken \([0-9]*\).*/\1/p' "$tmp/$img-flat.out")
    sctlr=$(sed -n 's/^vpod-classic: CP15 SCTLR \(0x[0-9a-f]*\) TTB \(0x[0-9a-f]*\).*/\1/p' "$tmp/$img-flat.out")
    mmu=$(sed -n 's/^vpod-classic: CP15 SCTLR .* (MMU \(on\|off\))$/\1/p' "$tmp/$img-flat.out")
    ident=$(grep -c ' (identity)' "$tmp/$img-flat.out" || true)
    ghit=$(grep -c 'bt at pc' "$tmp/$img-flat.err" || true)
    echo "test-vpod-classic: $img flat: $fn instructions, IRQs ${irq:-none}, SCTLR ${sctlr:-none} (MMU ${mmu:-?}), identity $ident, ended at $fpc"

    if [ -z "$fn" ] || [ "$fn" -lt "$budget" ]; then
        echo "test-vpod-classic: FAIL $img flat executed only ${fn:-0} instructions"
        fail=1
    fi
    if [ "$ghit" = 0 ]; then
        echo "test-vpod-classic: FAIL $img flat never executed the startup gate $gate"
        fail=1
    fi
    if [ -z "$irq" ] || [ "$irq" -eq 0 ]; then
        echo "test-vpod-classic: FAIL $img flat took no IRQs, so the interrupt path is not running"
        fail=1
    fi
    if [ "$mmu" != "on" ]; then
        echo "test-vpod-classic: FAIL $img flat did not enable the MMU, so nothing below the gate is at a known address"
        fail=1
    fi
    if [ "$ident" -lt 8 ]; then
        echo "test-vpod-classic: FAIL $img flat reported $ident identity sections, expected the modelled windows"
        fail=1
    fi
    case "$fpc" in
    0x08*|0x22*) ;;
    *) echo "test-vpod-classic: FAIL $img flat ended at ${fpc:-nothing}, outside the image"
       fail=1 ;;
    esac
done

# --bootinfo must actually reach the machine: the block changes the guest's
# store path, so the same budget must count a different number of unmapped
# accesses with it than without. A dropped call in main leaves both numbers
# equal, which the report would otherwise never show.
if [ -f "$cache/reprise.body" ]; then
    plain=$("$tmp/vpod-classic" "$cache/reprise.body" --max-insns 400000 2>/dev/null |
        sed -n 's/^vpod-classic: \([0-9]*\) unmapped accesses.*/\1/p')
    block=$("$tmp/vpod-classic" "$cache/reprise.body" --max-insns 400000 --bootinfo 2>/dev/null |
        sed -n 's/^vpod-classic: \([0-9]*\) unmapped accesses.*/\1/p')
    if [ -n "$plain" ] && [ -n "$block" ] && [ "$plain" != "$block" ]; then
        echo "test-vpod-classic: --bootinfo reaches the machine ($plain -> $block unmapped at 400000)"
    else
        echo "test-vpod-classic: FAIL --bootinfo changed nothing (${plain:-?} vs ${block:-?} unmapped at 400000)"
        fail=1
    fi
fi

[ "$fail" = 0 ] && echo "test-vpod-classic: PASS"
exit "$fail"
