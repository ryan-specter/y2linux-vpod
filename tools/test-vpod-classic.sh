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
#                Past the gate the flat run is also held to the interrupt
#                contract: it must reach the click-wheel event wait at
#                0x08364350, take no interrupt faster than one per 500
#                instructions, and acknowledge every one of them through the
#                modelled VIC+0xF00 source register plus the per-source clear
#                behind the controller (one read, one write and one clear per
#                interrupt). It must also touch no address the machine does
#                not model, because an unmodelled address is a zero the guest
#                is reading as data.
#
# The flat pass carries --bootinfo, which is the SysInfo block the boot ROM
# fills for the guest: without it the guest's own allocator reads the DRAM size
# as zero and faults at instruction 2,449,175, one instruction past the startup
# gate. With it the same image runs on past peripheral init, so it is part of
# the machine being modelled, not a trace option.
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
    checks=$(grep -c '^ok' "$tmp/selftest.out")
    # A check that silently stops running would otherwise be invisible: the
    # disk pass adds eight checks (the FAT32 read, the width reads, the write
    # checks and the sector-boundary cases), so its floor is higher.
    if [ -n "$disk" ]; then min=58; else min=50; fi
    if [ "$checks" -lt "$min" ]; then
        echo "test-vpod-classic: FAIL self-test ran $checks checks, expected at least $min"
        fail=1
    fi
    echo "test-vpod-classic: device self-test PASS ($checks checks)"
fi

first=
mfirst=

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
    VPOD_BT=$gate "$tmp/vpod-classic" "$body" "$@" --flat --bootinfo \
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

    # Milestone run. 0x08364350 is the click-wheel driver's event wait: it is
    # reached only after the controller answers a scan, so its break proves the
    # boot got past peripheral init instead of stalling on a device. The same
    # run carries --servicemap, so the interrupt behaviour is measured: a
    # workable machine reads the serviced source once and acknowledges it once
    # per interrupt, so those counts must equal the IRQ count exactly. A storm
    # shows up as an IRQ count near the instruction count; a line that never
    # drops shows up as acks far below the IRQs, or no IRQs at all.
    wheelpc=0x08364350
    mile=10000000
    set -- --max-insns $mile
    [ -f "$disk" ] && set -- "$@" --disk "$disk"
    VPOD_BT=$wheelpc "$tmp/vpod-classic" "$body" "$@" --flat --bootinfo \
        --servicemap \
        >"$tmp/$img-mile.out" 2>"$tmp/$img-mile.err"

    mirq=$(sed -n 's/^vpod-classic: IRQs taken \([0-9]*\).*/\1/p' "$tmp/$img-mile.out")
    mpc=$(sed -n 's/^vpod-classic: budget ended at pc \(0x[0-9a-f]*\).*/\1/p' "$tmp/$img-mile.out")
    whit=$(grep -c 'bt at pc' "$tmp/$img-mile.err" || true)
    munm=$(grep -c 'first unmapped access' "$tmp/$img-mile.out" || true)
    ackr=$(sed -n 's/^  0x38e00f00  4B read *\([0-9][0-9]*\).*/\1/p' "$tmp/$img-mile.out" | head -1)
    ackw=$(sed -n 's/^  0x38e00f00  4B write *\([0-9][0-9]*\).*/\1/p' "$tmp/$img-mile.out" | head -1)
    edge=$(sed -n 's/^  0x38e02008  4B write *\([0-9][0-9]*\).*/\1/p' "$tmp/$img-mile.out" | head -1)
    wheel=$(sed -n 's/^  0x3c20000c  4B read *\([0-9][0-9]*\).*/\1/p' "$tmp/$img-mile.out" | head -1)
    echo "test-vpod-classic: $img milestone: IRQs ${mirq:-none}, source reads ${ackr:-none}, acks ${ackw:-none}, per-source clears ${edge:-none}, wheel status ${wheel:-none}, ended at ${mpc:-none}"

    if [ "${whit:-0}" = 0 ]; then
        echo "test-vpod-classic: FAIL $img never reached the click-wheel wait at $wheelpc"
        fail=1
    fi
    if [ "${munm:-0}" != 0 ]; then
        echo "test-vpod-classic: FAIL $img read an address the machine does not model inside $mile instructions"
        fail=1
    fi
    if [ -z "$mirq" ] || [ "$mirq" -lt 100 ]; then
        echo "test-vpod-classic: FAIL $img took ${mirq:-0} IRQs, too few to be real timer ticks"
        fail=1
    fi
    if [ -n "$mirq" ] && [ "$mirq" -gt $((mile / 500)) ]; then
        echo "test-vpod-classic: FAIL $img took $mirq IRQs in $mile instructions (storm: more than one per 500)"
        fail=1
    fi
    if [ -z "$ackr" ] || [ "$ackr" != "$mirq" ]; then
        echo "test-vpod-classic: FAIL $img read the serviced source ${ackr:-0} times for $mirq IRQs (expected one each)"
        fail=1
    fi
    if [ -z "$ackw" ] || [ "$ackw" != "$mirq" ]; then
        echo "test-vpod-classic: FAIL $img acknowledged ${ackw:-0} of $mirq IRQs through +0xF00"
        fail=1
    fi
    if [ -z "$edge" ] || [ "$edge" != "$mirq" ]; then
        echo "test-vpod-classic: FAIL $img cleared ${edge:-0} per-source bits for $mirq IRQs"
        fail=1
    fi
    if [ -z "$wheel" ] || [ "$wheel" -lt 1 ]; then
        echo "test-vpod-classic: FAIL $img never read the click-wheel status register"
        fail=1
    fi
    case "$mpc" in
    0x08*|0x22*) ;;
    *) echo "test-vpod-classic: FAIL $img milestone run ended at ${mpc:-nothing}, outside the image"
       fail=1 ;;
    esac
    if [ -n "$mfirst" ] && [ "$mfirst" != "$mirq/$mpc/$wheel" ]; then
        echo "test-vpod-classic: FAIL images disagree past the gate ($mfirst vs $mirq/$mpc/$wheel)"
        fail=1
    fi
    mfirst="$mirq/$mpc/$wheel"
done

# The CFW body carries a payload appended after the stock OS image, and the OS
# calls into it by absolute branch (bl 0x08b3d788 at 0x0817a88c). The machine
# places it the way the loader does, so a run past that call has to show the
# placement, the interrupts that follow and no fetch of the fill the region used
# to be. The split is a fact of the image, not of the file name: a body that is
# only the stock OS image must be reported as carrying no payload.
#
# The budget is 30 M because that is past everything the old stops sat on: the
# zero walk at 0x0873e204 (18,925,208) and the payload's table reads at
# 0x08b40bd4, which the CPU serves by rotating the aligned word (spec: an
# unaligned LDR on ARMv5 is a rotate, not an abort) and which the machine used
# to refuse as unmapped. The OS's own table walk (ldr r6,[r0],#4 at 0x0817a874)
# hands the payload its r6, so a served table is what lets the payload run.
if [ -f "$cache/reprise.body" ]; then
    psize=$(wc -c <"$cache/reprise.body")
    pwant=$((psize - 0xa23d00))
    set -- --max-insns 30000000 --bootinfo --flat
    [ -f "$disk" ] && set -- "$@" --disk "$disk"
    "$tmp/vpod-classic" "$cache/reprise.body" "$@" >"$tmp/payload.out" 2>"$tmp/payload.err" || true
    pplaced=$(sed -n 's/^vpod: placed \([0-9][0-9]*\) CFW payload bytes at 0x08b3c000.*/\1/p' \
        "$tmp/payload.err")
    pirq=$(sed -n 's/^vpod-classic: IRQs taken \([0-9][0-9]*\).*/\1/p' "$tmp/payload.out")
    pzero=$(sed -n 's/^vpod: first zero instruction at pc \(0x[0-9a-f]*\).*/\1/p' \
        "$tmp/payload.err")
    pfault=$(grep -c 'unmapped fetch' "$tmp/payload.err" || true)
    ptab=$(grep -c 'unmapped read 0x08b40' "$tmp/payload.err" || true)
    pstop=$(sed -n 's/^vpod-classic: stopped: \(.*\)/\1/p' "$tmp/payload.out")
    echo "test-vpod-classic: reprise payload: placed ${pplaced:-none} of $pwant bytes, IRQs ${pirq:-none}, stopped ${pstop:-none}, table reads unserved ${ptab:-0}, first zero fetch ${pzero:-none}"

    if [ "${pplaced:-0}" != "$pwant" ]; then
        echo "test-vpod-classic: FAIL the CFW payload was not placed (body has $pwant bytes past 0xa23d00)"
        fail=1
    fi
    if [ "${pstop:-}" != "instruction limit" ]; then
        echo "test-vpod-classic: FAIL the 30 M run stopped early (\"${pstop:-nothing}\")"
        fail=1
    fi
    if [ -z "$pirq" ] || [ "$pirq" -le 412 ]; then
        echo "test-vpod-classic: FAIL the run past the payload call took ${pirq:-0} IRQs, no more than the 18.9 M stop"
        fail=1
    fi
    if [ "${ptab:-0}" != 0 ]; then
        echo "test-vpod-classic: FAIL the payload read its own table at 0x08b40bd4 as unmapped"
        fail=1
    fi
    if [ "${pfault:-0}" != 0 ]; then
        echo "test-vpod-classic: FAIL the guest fetched an address the machine does not model"
        fail=1
    fi
    case "$pzero" in
    0x08b3d788) echo "test-vpod-classic: FAIL the guest still fetched the payload entry as zeros"
                fail=1 ;;
    esac
fi

# The guest finishes bringing itself up and parks in its own idle loop at IRAM
# 0x22003b70: mcr p15,0,r0,c7,c0,4 (wait for interrupt) inside a backward
# branch, with IRQs enabled (CPSR I=0) and timer 1 armed (CON bit 12, compare
# 6000 ECLK ticks = 500 us). Busy-executing that loop made the instruction
# budget the only clock the machine had. WFI now sleeps the way the core does:
# the timers advance and the core wakes on the line, so the guest covers real
# time and the interrupt path runs into the thousands rather than the hundreds.
if [ -f "$cache/reprise.body" ]; then
    set -- --seconds 3 --bootinfo --flat --dump --servicemap
    [ -f "$disk" ] && set -- "$@" --disk "$disk"
    VPOD_STORE_WATCH=0x38e02008 VPOD_STORE_RANGE=0x3c700020:4 \
        "$tmp/vpod-classic" "$cache/reprise.body" "$@" \
        >"$tmp/idle.out" 2>"$tmp/idle.err" || true
    wirq=$(sed -n 's/^vpod-classic: IRQs taken \([0-9][0-9]*\).*/\1/p' "$tmp/idle.out")
    wstop=$(sed -n 's/^vpod-classic: stopped: \(.*\)/\1/p' "$tmp/idle.out")
    wsleep=$(sed -n 's/^vpod-classic: WFI sleeps \([0-9][0-9]*\).*/\1/p' "$tmp/idle.out")
    wread=$(sed -n 's/^  0x38e00f00  4B read *\([0-9][0-9]*\).*/\1/p' "$tmp/idle.out" | head -1)
    wack=$(sed -n 's/^  0x38e02008  4B write *\([0-9][0-9]*\).*/\1/p' "$tmp/idle.out" | head -1)
    wclr=$(sed -n 's/^  0x38e00f00  4B write *\([0-9][0-9]*\).*/\1/p' "$tmp/idle.out" | head -1)
    echo "test-vpod-classic: reprise idle: stopped ${wstop:-none}, IRQs ${wirq:-none}, WFI sleeps ${wsleep:-none}, source reads ${wread:-none}, acks ${wack:-none}, clears ${wclr:-none}"

    if [ "${wstop:-}" != "time limit" ]; then
        echo "test-vpod-classic: FAIL the WFI run did not end on its time limit (\"${wstop:-nothing}\")"
        fail=1
    fi
    if [ -z "${wirq:-}" ] || [ "$wirq" -le 10000 ]; then
        echo "test-vpod-classic: FAIL the sleeping guest took ${wirq:-0} IRQs, still in the hundreds"
        fail=1
    fi
    if [ -z "${wsleep:-}" ] || [ "$wsleep" -le 10000 ]; then
        echo "test-vpod-classic: FAIL the core slept ${wsleep:-0} times, so WFI is not modelled"
        fail=1
    fi
    for w in "$wread" "$wack" "$wclr"; do
        if [ -z "$w" ] || [ "$w" -le 10000 ]; then
            echo "test-vpod-classic: FAIL per-source servicing is still in the hundreds (reads $wread, acks $wack, clears $wclr)"
            fail=1
        fi
    done
    # One interrupt can be in flight when the run is cut off, so the ack count
    # may lead the source clear by one; more than that is a lost acknowledge.
    if [ "$(( ${wread:-0} - ${wack:-0} ))" -gt 1 ] ||
        [ "$(( ${wack:-0} - ${wread:-0} ))" -gt 1 ] ||
        [ "$(( ${wack:-0} - ${wclr:-0} ))" -gt 1 ] ||
        [ "$(( ${wclr:-0} - ${wack:-0} ))" -gt 1 ]; then
        echo "test-vpod-classic: FAIL the interrupt contract broke: reads $wread, acks $wack, clears $wclr"
        fail=1
    fi
    if ! grep -q 'store 4@0x38e02008' "$tmp/idle.err"; then
        echo "test-vpod-classic: FAIL VPOD_STORE_WATCH did not see the interrupt acknowledge"
        fail=1
    fi
    if ! grep -q 'first store into 0x3c700020' "$tmp/idle.err"; then
        echo "test-vpod-classic: FAIL VPOD_STORE_RANGE did not see the timer status clear"
        fail=1
    fi
    if ! grep -q 'before the time limit' "$tmp/idle.err"; then
        echo "test-vpod-classic: FAIL the pc ring was not dumped for the time-limited run"
        fail=1
    fi
    if grep -q 'unmapped fetch' "$tmp/idle.err"; then
        echo "test-vpod-classic: FAIL the sleeping guest fetched unmapped memory"
        fail=1
    fi

    # Where the guest executes, and which interrupts it services, decide whether
    # the run is doing device work or only answering the tick. This image
    # enables VIC0 lines 0,1,2,3,8,16,17,21,23,24,29. Three have a source behind
    # them and each one is the guest's own doing: line 8 is the 2 kHz timer,
    # line 23 is the click-wheel controller's packet-ready, and line 21 is
    # I2C0's byte interrupt, which fires only while the PMU transfer the boot
    # starts is in flight. Line 18, which an older note called the render pump,
    # is not enabled at all, so servicing it would mean the machine had invented
    # an event. The engine block the guest does drive is polled from
    # 0x083621b4, and that pc is the coverage evidence.
    wlines=$(grep -c '^vpod-classic: IRQ line' "$tmp/idle.out" || true)
    wline18=$(grep -c '^vpod-classic: IRQ line 18' "$tmp/idle.out" || true)
    wline8=$(awk '/^vpod-classic: IRQ line 8/{print $NF}' "$tmp/idle.out")
    weng=$(sed -n 's/^  0x3c600010  4B read *\([0-9][0-9]*\).*/\1/p' "$tmp/idle.out" | head -1)
    wengrd=$(sed -n 's/^  0x3c600010  4B read *[0-9][0-9]*  first pc \(0x[0-9a-f]*\).*/\1/p' "$tmp/idle.out" | head -1)
    wengwr=$(sed -n 's/^  0x3c600000  4B write *[0-9][0-9]*  first pc \(0x[0-9a-f]*\).*/\1/p' \
        "$tmp/idle.out" | head -1)
    wline23=$(awk '/^vpod-classic: IRQ line 23/{print $NF}' "$tmp/idle.out")
    wline21=$(awk '/^vpod-classic: IRQ line 21/{print $NF}' "$tmp/idle.out")
    echo "test-vpod-classic: reprise events: IRQ lines serviced ${wlines:-none} (line 8 ${wline8:-none}, I2C0 21 ${wline21:-0}, wheel 23 ${wline23:-0}), engine reads ${weng:-none} from ${wengrd:-none}, engine writes from ${wengwr:-none}"

    wcmd=$(sed -n 's/^  0x3c20001c  4B write *\([0-9][0-9]*\)  first pc \(0x[0-9a-f]*\).*/\2/p' \
        "$tmp/idle.out" | head -1)
    if [ -z "${wline8:-}" ] || [ "$wline8" -le 10000 ]; then
        echo "test-vpod-classic: FAIL the 2 kHz tick is not being serviced (line 8 ${wline8:-none})"
        fail=1
    fi
    if [ "${wline23:-0}" -lt 1 ]; then
        echo "test-vpod-classic: FAIL VIC0 line 23 (click-wheel controller) was never serviced, so the wheel model never reached its packet-ready condition"
        fail=1
    fi
    if [ "${wline21:-0}" -lt 100 ]; then
        echo "test-vpod-classic: FAIL VIC0 line 21 (I2C0) was serviced ${wline21:-0} times; the PMU transfer the boot opens is not completing"
        fail=1
    fi
    wbad=$(grep '^vpod-classic: IRQ line' "$tmp/idle.out" |
        awk '$4 != 8 && $4 != 21 && $4 != 23 {print $4}' | sort -u | tr '\n' ' ')
    if [ -n "${wbad:-}" ]; then
        echo "test-vpod-classic: FAIL interrupt line(s) ${wbad}were serviced; only the tick (8), I2C0 (21) and the wheel (23) have a source behind them in this image"
        fail=1
    fi
    if [ "${wline18:-0}" != 0 ]; then
        echo "test-vpod-classic: FAIL VIC0 line 18 was serviced, but this image never enables that line"
        fail=1
    fi
    if [ "${wcmd:-}" != "0x08364514" ]; then
        echo "test-vpod-classic: FAIL the wheel command register is not driven from 0x08364514 (first writer ${wcmd:-none})"
        fail=1
    fi
    if [ -z "${weng:-}" ] || [ "$weng" -le 1000 ] || [ "${wengrd:-}" != "0x083621b4" ] ||
        [ "${wengwr:-}" != "0x083621dc" ]; then
        echo "test-vpod-classic: FAIL the engine block 0x3C600000 is not driven from 0x083621b4/0x083621dc (reads ${weng:-none} from ${wengrd:-none}, writes from ${wengwr:-none})"
        fail=1
    fi
fi

if [ -f "$cache/osos-2.0.5.body" ]; then
    set -- --max-insns 18930000 --bootinfo --flat
    [ -f "$disk" ] && set -- "$@" --disk "$disk"
    "$tmp/vpod-classic" "$cache/osos-2.0.5.body" "$@" >/dev/null 2>"$tmp/nopayload.err" || true
    if ! grep -q 'body carries no CFW payload' "$tmp/nopayload.err"; then
        echo "test-vpod-classic: FAIL the stock body was not recognised as carrying no payload"
        fail=1
    fi
fi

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
