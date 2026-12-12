#!/usr/bin/env bash
# Deploy the RAM-backed guest runtime to the Y2 and measure before and after.
#
# One command, with the player reachable over USB or Wi-Fi:
#
#     firmware/poc/deploy-and-measure.sh
#     Y2_HOST=root@192.168.1.134 \
#     Y2_SSH_OPTS='-o UserKnownHostsFile=/tmp/y2_known_hosts -o StrictHostKeyChecking=no' \
#         firmware/poc/deploy-and-measure.sh
#
# What it does, in order:
#   1. checks that the player answers over SSH, then takes the device lock
#      (a lock younger than 30 minutes that is not ours is waited out; an
#      older one is reported as stale and taken);
#   2. refreshes S85user-debug and y2_udebug.ko and applies the module, so the
#      measurements are not on the kernel's user_debug=31 slow path; stops only
#      the guest (podium-emulator, runner-y2, aplay) and the conduit; never
#      podium-usbd, podium-radio, umtprd or a platform daemon;
#   3. cold-boots the installed runtime and records the "before" numbers
#      (boot time, trap cost, 20-detent scroll, 60 s audio window, microSD I/O);
#   4. copies runner-y2 and podium-emulator as .new, verifies both md5 sums,
#      and moves them into place, keeping .prev copies;
#   5. cold-boots the new runtime, requires the log line "DRAM_BACKING_OK
#      memfd" (or ashmem), and rolls both binaries back and aborts if the
#      marker is missing or names the file fallback;
#   6. records the "after" numbers (including the trap cost, audio lost/gap and
#      microSD sectors) and writes summary.txt.
#
# Results: firmware/.cache/poc/measure/<timestamp>/ on this computer, with
# before.txt, after.txt, the runner logs and summary.txt. The player keeps
# its previous binaries as runner-y2.prev / podium-emulator.prev until the
# next deploy.
#
# Environment: Y2_HOST (root@10.42.0.1), Y2_SSH_KEY (~/.ssh/y2_ed25519),
# Y2_SSH_OPTS (extra ssh/scp options, space-separated; empty by default),
# RUNNER, EMU, PERF_KO, PERF_SH, TRAP_NS_MAX (30000), MODE (ipod), STEPS (20),
# GAP (0.3), AUDIO_SECONDS (60), PLAYBACK (1), BOOT_TIMEOUT (300),
# LOCK_WAIT (1800). MODE=rockbox:<id> boots that build from the vPod drive;
# its scroll, trap and disk numbers are comparable, but the playback route is
# retailOS-specific, so use PLAYBACK=0 for it.
#
# The deploy gate can be checked without a player:
#     firmware/poc/deploy-and-measure.sh --check-marker "DRAM_BACKING_OK file"
set -euo pipefail

HOST=${Y2_HOST:-root@10.42.0.1}
KEY=${Y2_SSH_KEY:-$HOME/.ssh/y2_ed25519}
RUNNER=${RUNNER:-firmware/.cache/poc/runner-y2}
EMU=${EMU:-firmware/poc/podium-emulator}
MODE=${MODE:-ipod}
STEPS=${STEPS:-20}
GAP=${GAP:-0.3}
AUDIO_SECONDS=${AUDIO_SECONDS:-60}
PLAYBACK=${PLAYBACK:-1}
BOOT_TIMEOUT=${BOOT_TIMEOUT:-300}
LOCK_WAIT=${LOCK_WAIT:-1800}
OUT=${OUT:-firmware/.cache/poc/measure/$(date +%Y%m%d-%H%M%S)}
# The trap tax: the boot image passes user_debug=31, so the kernel writes a
# register report for every guest entry (about 155 us instead of 4.2 us).
# S85user-debug and y2_udebug.ko clear it until the next boot. The installer
# ships both; the deploy refreshes them so a reboot or a kernel update cannot
# quietly put every measurement back on the slow path.
PERF_KO=${PERF_KO:-firmware/.cache/kmod/y2_udebug.ko}
PERF_SH=${PERF_SH:-firmware/poc/S85user-debug}
TRAP_NS_MAX=${TRAP_NS_MAX:-30000}

say() { printf '%s\n' "$*"; }
die() { printf 'ABORT: %s\n' "$*" >&2; exit 1; }

# The mode file is written into a remote shell command below: keep it to the
# forms the conduit understands, so a stray quote cannot change the command.
case "$MODE" in
    ipod|rockbox|rockbox:[A-Za-z0-9_-]*) ;;
    *) die "MODE must be ipod, rockbox or rockbox:<id>" ;;
esac

# The only marker the deploy gate accepts. It must name a RAM mechanism that
# this filesystem test cannot confuse with the flash-backed A/B path.
ram_marker_ok() {
    case "${1:-}" in
        "DRAM_BACKING_OK memfd"|"DRAM_BACKING_OK ashmem") return 0 ;;
        *) return 1 ;;
    esac
}

# Refresh and apply the trap-tax files. A failure here is a warning, not an
# abort: the DRAM deploy does not depend on them, and the trap check below
# reports whether the measurements are on the slow path anyway.
install_cheap_traps() {
    local ko_md5 sh_md5
    if [ -f "$PERF_KO" ] && [ -f "$PERF_SH" ]; then
        ko_md5=$(md5sum "$PERF_KO" | awk '{print $1}')
        sh_md5=$(md5sum "$PERF_SH" | awk '{print $1}')
        if "${SCP[@]}" "$PERF_KO" "$HOST:/data/podium/y2_udebug.ko.new" &&
           "${SCP[@]}" "$PERF_SH" "$HOST:/etc/init.d/S85user-debug.new"; then
            if [ "$("${SSH[@]}" 'md5sum /data/podium/y2_udebug.ko.new' | awk '{print $1}')" = "$ko_md5" ] &&
               [ "$("${SSH[@]}" 'md5sum /etc/init.d/S85user-debug.new' | awk '{print $1}')" = "$sh_md5" ]; then
                if "${SSH[@]}" 'chmod 0644 /data/podium/y2_udebug.ko.new
chmod 0755 /etc/init.d/S85user-debug.new
mv /data/podium/y2_udebug.ko.new /data/podium/y2_udebug.ko
mv /etc/init.d/S85user-debug.new /etc/init.d/S85user-debug'; then
                    say "trap-tax files installed (module $ko_md5)"
                else
                    say "WARNING: could not install the trap-tax files; keeping the player's copies"
                fi
            else
                say "WARNING: trap-tax file md5 mismatch; keeping the player's copies"
            fi
        else
            say "WARNING: could not copy the trap-tax files; keeping the player's copies"
        fi
    else
        say "WARNING: no trap-tax files on this computer; using the player's copies"
    fi
    "${SSH[@]}" 'if [ -x /etc/init.d/S85user-debug ]; then /etc/init.d/S85user-debug start; fi' || true
}

# The runner prints "cpu: one trap costs N ns" at start. About 4 us means
# user_debug is 0; about 155 us means the boot image's report is back and the
# scroll numbers are measuring kernel logging as much as the runtime.
trap_ns() {
    "${SSH[@]}" 'grep -m1 "one trap costs" /data/podium/run/runner.log 2>/dev/null | awk "{print \$5}"' || true
}

trap_check() {
    case "${1:-}" in
        ''|*[!0-9]*) say "WARNING: no trap calibration in the $2 log"; return ;;
    esac
    if [ "$1" -gt "$TRAP_NS_MAX" ]; then
        say "WARNING: one trap costs $1 ns (over $TRAP_NS_MAX): user_debug is not 0; the $2 numbers include the kernel's per-trap report"
    else
        say "trap cost $2: $1 ns"
    fi
}

# --check-marker <line>: test the gate without a device. Prints ok or refused.
if [ "${1:-}" = "--check-marker" ]; then
    if ram_marker_ok "${2:-}"; then echo ok; exit 0; else echo refused; exit 1; fi
fi

[ -f "$RUNNER" ] || die "no runner at $RUNNER"
[ -f "$EMU" ] || die "no front end at $EMU"
mkdir -p "$OUT"

# Y2_SSH_OPTS exists for reaching the player by Wi-Fi when its host key is
# not in this account's known_hosts (the USB and Wi-Fi listeners share one
# key, but a regenerated key invalidates an old entry). The options are
# word-split on spaces; they never carry a secret.
SSH_OPTS=${Y2_SSH_OPTS:-}
SSH=(ssh $SSH_OPTS -i "$KEY" -o BatchMode=yes -o ConnectTimeout=10 "$HOST")
SCP=(scp -q $SSH_OPTS -i "$KEY" -o BatchMode=yes)

say "== reachability =="
"${SSH[@]}" true || die "$HOST does not answer. Power-cycle the Y2 (hold Power), plug the cable in, then run this command again."

say "== device lock =="
took=0
release_lock() {
    if [ "$took" = 1 ]; then
        # Remove only a lock that is still ours: another agent may have taken
        # it over if this run outlived the 30-minute staleness window.
        "${SSH[@]}" 'case "$(cat /data/podium/LOCK 2>/dev/null)" in deploy-measure\ *) rm -f /data/podium/LOCK;; esac' >/dev/null 2>&1 || true
    fi
}
trap release_lock EXIT

deadline=$(( $(date +%s) + LOCK_WAIT ))
while :; do
    lock=$("${SSH[@]}" 'cat /data/podium/LOCK 2>/dev/null' || true)
    [ -n "$lock" ] || break
    case "$lock" in
        deploy-measure\ *) say "taking our own lock: $lock"; break ;;
    esac
    ts=${lock##* }
    [[ "$ts" =~ ^[0-9]+$ ]] || ts=0
    age=$(( $(date +%s) - ts ))
    if [ "$age" -ge 1800 ]; then
        say "taking the stale lock ($age s old): $lock"
        break
    fi
    [ "$(date +%s)" -lt "$deadline" ] || die "the lock is still held after ${LOCK_WAIT}s: $lock"
    say "lock held ($age s old): $lock; waiting 15 s"
    sleep 15
done
"${SSH[@]}" "printf 'deploy-measure %s\n' '$(date +%s)' > /data/podium/LOCK"
took=1

say "== trap tax =="
install_cheap_traps

# Stop only the guest. podium-usbd, podium-radio, umtprd and the platform
# daemons own the USB gadget and the radio; killing them takes SSH down.
stop_guest() {
    "${SSH[@]}" '/etc/init.d/S90conduit stop >/dev/null 2>&1 || true
for p in /proc/[0-9]*; do n=$(cat "$p/comm" 2>/dev/null); case "$n" in podium-emulator|runner-y2|aplay) kill -9 "${p#/proc/}" 2>/dev/null;; esac; done
sleep 2'
}

# Cold-boot the guest through the conduit. Deleting the snapshot makes the
# before and after runs comparable; deleting runner.log means a marker that
# is read afterwards cannot be stale.
start_guest() {
    "${SSH[@]}" "printf '%s' '$MODE' > /data/podium/mode
touch /data/podium/autoboot
rm -f /data/podium/run/snap.bin /data/podium/run/guest-dram.bin /data/podium/run/runner.log
setsid /etc/init.d/S90conduit start </dev/null >/dev/null 2>&1 &"
}

# Wait until the runner has presented a frame. Prints the seconds it took,
# returns 1 on timeout.
boot_seconds() {
    local start now n
    start=$(date +%s)
    while :; do
        now=$(date +%s)
        if [ $((now - start)) -ge "$BOOT_TIMEOUT" ]; then return 1; fi
        n=$("${SSH[@]}" 'p=$(pidof runner-y2 2>/dev/null); n=$(grep -o "presents [0-9]*" /data/podium/run/runner.log 2>/dev/null | tail -1 | awk "{print \$2}"); if [ -n "$p" ] && [ -n "$n" ] && [ "$n" -gt 0 ]; then echo "$n"; fi' || true)
        if [ -n "$n" ]; then echo $((now - start)); return 0; fi
        sleep 2
    done
}

# The stable marker the deploy gate requires, or empty after 30 s.
wait_marker() {
    local i line
    for i in $(seq 1 30); do
        line=$("${SSH[@]}" 'grep -m1 "DRAM_BACKING_OK" /data/podium/run/runner.log 2>/dev/null' || true)
        [ -n "$line" ] && { printf '%s\n' "$line"; return 0; }
        sleep 1
    done
    return 1
}

measure() {
    local tag=$1
    if ! "${SSH[@]}" "/data/podium/test/measure-once.sh $STEPS $GAP $AUDIO_SECONDS $PLAYBACK" > "$OUT/$tag.txt" 2>&1; then
        say "measurement '$tag' failed:"; cat "$OUT/$tag.txt"; return 1
    fi
    cat "$OUT/$tag.txt"
}

copy_log() {
    local tag=$1
    "${SSH[@]}" "cp /data/podium/run/runner.log /data/podium/test/runner-$tag.log 2>/dev/null || true"
    "${SCP[@]}" "$HOST:/data/podium/test/runner-$tag.log" "$OUT/" 2>/dev/null || true
}

rollback() {
    stop_guest
    "${SSH[@]}" 'if [ -f /data/podium/guest/runner-y2.prev ]; then mv /data/podium/guest/runner-y2.prev /data/podium/guest/runner-y2; fi
if [ -f /usr/bin/podium-emulator.prev ]; then mv /usr/bin/podium-emulator.prev /usr/bin/podium-emulator; fi'
    say "rolled the previous binaries back"
}

deploy() {
    local want_r want_e r_md5 e_md5
    want_r=$(md5sum "$RUNNER" | awk '{print $1}')
    want_e=$(md5sum "$EMU" | awk '{print $1}')
    "${SCP[@]}" "$RUNNER" "$HOST:/data/podium/guest/runner-y2.new" || die "copying the runner failed"
    "${SCP[@]}" "$EMU" "$HOST:/usr/bin/podium-emulator.new" || die "copying the front end failed"
    r_md5=$("${SSH[@]}" 'md5sum /data/podium/guest/runner-y2.new' | awk '{print $1}')
    e_md5=$("${SSH[@]}" 'md5sum /usr/bin/podium-emulator.new' | awk '{print $1}')
    [ "$r_md5" = "$want_r" ] || die "runner md5 mismatch: device $r_md5, host $want_r"
    [ "$e_md5" = "$want_e" ] || die "front end md5 mismatch: device $e_md5, host $want_e"
    say "md5 ok: runner $want_r, front end $want_e"
    "${SSH[@]}" 'cp -p /data/podium/guest/runner-y2 /data/podium/guest/runner-y2.prev 2>/dev/null || true
cp -p /usr/bin/podium-emulator /usr/bin/podium-emulator.prev 2>/dev/null || true
chmod 0755 /data/podium/guest/runner-y2.new /usr/bin/podium-emulator.new
mv /data/podium/guest/runner-y2.new /data/podium/guest/runner-y2
mv /usr/bin/podium-emulator.new /usr/bin/podium-emulator'
    say "$want_r" > "$OUT/runner.md5"
    say "$want_e" > "$OUT/front-end.md5"
    # The overlay snapshot must name these builds, or the next S90 start puts
    # the old /usr/bin copy back before the guest starts.
    "${SSH[@]}" 'if [ -x /usr/bin/iridium-repair ]; then /usr/bin/iridium-repair snapshot; fi' \
        || die "could not refresh the Iridium overlay snapshot"
}

# The measurement helper, installed next to the existing test scripts.
helper=$(mktemp)
cat > "$helper" <<'MEASURE'
#!/bin/sh
# One measurement on the player: a fixed wheel scroll and an audio window.
# Called by deploy-and-measure.sh; prints key=value lines. The guest must
# already have presented a frame. Nothing on the player is modified except
# the key FIFO and the files this script writes.
#
# Besides the scroll and audio counters it records the microSD sectors read
# and written over the window (the old file-backed DRAM wrote the guest's
# dirty pages here) and the largest audio gap sampled during the window.
set -u
RUN=/data/podium/run
KEYS=$RUN/keys.fifo
STEPS=${1:-20}
GAP=${2:-0.3}
AUDIO=${3:-60}
PLAYBACK=${4:-1}
P=$(pidof runner-y2 2>/dev/null | awk '{print $1}')
[ -n "$P" ] || { echo "error=no-runner"; exit 1; }
[ -p "$KEYS" ] || { echo "error=no-keys-fifo"; exit 1; }
cpu() { awk '{print $14+$15}' "/proc/$P/stat"; }
presents() { grep -o 'presents [0-9]*' "$RUN/runner.log" 2>/dev/null | tail -1 | awk '{print $2}'; }
audiokb() { v=$(grep -o 'audio [0-9]* KB' "$RUN/runner.log" 2>/dev/null | tail -1 | awk '{print $2}'); echo "${v:-0}"; }
now() { cut -d. -f1 /proc/uptime; }
key() { printf '%s' "$1" > "$KEYS"; }
# The block device behind /data: the vPod partition and the runtime's files
# share one card, so its whole-disk counters show the guest-DRAM write-back.
diskdev() { df /data 2>/dev/null | awk 'NR==2 {print $1}' | sed 's#.*/##; s/p[0-9]*$//'; }
diskio() { d=$(diskdev); [ -n "$d" ] && awk -v d="$d" '$3==d {print $6, $10; exit}' /proc/diskstats; }
# The status line carries cumulative lost bytes and the largest gap of the
# last status period; sampling it during the window keeps the true maximum.
audiolost() { v=$(grep -o '([0-9]* KB lost' "$RUN/runner.log" 2>/dev/null | tail -1 | tr -dc '0-9'); echo "${v:-0}"; }
audiogap() { v=$(grep -o 'gap [0-9]* ms' "$RUN/runner.log" 2>/dev/null | tail -1 | awk '{print $2}'); echo "${v:-0}"; }
# The runner status line's cumulative fault/undefined-instruction count: the
# guest entries that the trap cost applies to during this window.
guesttraps() { v=$(grep -o 'traps=[0-9]*' "$RUN/runner.log" 2>/dev/null | tail -1 | tr -dc '0-9'); echo "${v:-0}"; }

c0=$(cpu); t0=$(now); p0=$(presents); d0=$(diskio); l0=$(audiolost); tr0=$(guesttraps)
i=0
while [ "$i" -lt "$STEPS" ]; do key e; i=$((i+1)); sleep "$GAP"; done
sleep 1
echo "scroll_wall_s=$(( $(now) - t0 ))"
echo "scroll_cpu_ticks=$(( $(cpu) - c0 ))"
echo "scroll_frames=$(( $(presents) - p0 ))"

a0=$(audiokb)
if [ "$PLAYBACK" = 1 ]; then
    # The retailOS route toward the first song: Music, then down to Songs and
    # open and play. With an empty library this lands somewhere harmless; the
    # audio counter below then says whether a track produced PCM.
    key C; sleep 2.5
    key e; sleep 2.5
    key e; sleep 2.5
    key e; sleep 2.5
    key C; sleep 2.5
    key C; sleep 2.5
fi
maxgap=0
i=0
while [ "$i" -lt "$AUDIO" ]; do
    sleep 1
    g=$(audiogap)
    [ "$g" -gt "$maxgap" ] 2>/dev/null && maxgap=$g
    i=$((i+1))
done
a1=$(audiokb); l1=$(audiolost); d1=$(diskio); tr1=$(guesttraps)
set -- $d0; r0=${1:-0}; w0=${2:-0}
set -- $d1; r1=${1:-0}; w1=${2:-0}
echo "audio_window_s=$AUDIO"
echo "audio_kb=$((a1 - a0))"
echo "audio_total_kb=$a1"
echo "audio_lost_kb=$((l1 - l0))"
echo "audio_gap_ms=$maxgap"
echo "guest_traps=$((tr1 - tr0))"
echo "disk_dev=$(diskdev)"
echo "disk_read_sectors=$((r1 - r0))"
echo "disk_write_sectors=$((w1 - w0))"
MEASURE
"${SCP[@]}" "$helper" "$HOST:/data/podium/test/measure-once.sh"
rm -f "$helper"
"${SSH[@]}" 'chmod 0755 /data/podium/test/measure-once.sh'

say "== stopping the guest =="
stop_guest

say "== before: the installed runtime =="
start_guest
if boot_before=$(boot_seconds); then
    say "boot_before_s=$boot_before"
    measure before || say "the before measurement is incomplete"
    copy_log before
else
    say "the installed runtime did not reach a frame within ${BOOT_TIMEOUT}s; continuing with the deploy"
    "${SSH[@]}" 'tail -20 /data/podium/run/runner.log 2>/dev/null' || true
    boot_before=unavailable
fi
trap_before=$(trap_ns)
trap_check "$trap_before" before

say "== deploying =="
stop_guest
deploy

say "== after: the new runtime =="
start_guest
if ! marker=$(wait_marker); then
    "${SSH[@]}" 'tail -40 /data/podium/run/runner.log 2>/dev/null' || true
    rollback
    die "the runner did not log DRAM_BACKING_OK; the deploy was rolled back"
fi
say "dram: $marker"
if ! ram_marker_ok "$marker"; then
    rollback
    die "the runner did not use RAM-backed DRAM ($marker); rolled back"
fi
# The marker is printed before the DRAM mapping; a mapping failure would exit
# the runtime right after it. Catch that instead of waiting out the boot timeout.
if [ -z "$("${SSH[@]}" 'pidof runner-y2 2>/dev/null' || true)" ]; then
    "${SSH[@]}" 'tail -40 /data/podium/run/runner.log 2>/dev/null' || true
    rollback
    die "the new runtime exited before presenting a frame; rolled back"
fi
if ! boot_after=$(boot_seconds); then
    "${SSH[@]}" 'tail -40 /data/podium/run/runner.log 2>/dev/null' || true
    rollback
    die "the new runtime did not reach a frame within ${BOOT_TIMEOUT}s; rolled back"
fi
say "boot_after_s=$boot_after"
trap_after=$(trap_ns)
trap_check "$trap_after" after
measure after || say "the after measurement is incomplete"
copy_log after

{
    echo "dram_line=$marker"
    echo "mode=$MODE"
    echo "boot_before_s=${boot_before:-unavailable}"
    echo "boot_after_s=$boot_after"
    echo "trap_before_ns=${trap_before:-unknown}"
    echo "trap_after_ns=${trap_after:-unknown}"
    echo "before:"; cat "$OUT/before.txt" 2>/dev/null || true
    echo "after:"; cat "$OUT/after.txt" 2>/dev/null || true
    echo "runner_md5=$(cat "$OUT/runner.md5")"
    echo "front_end_md5=$(cat "$OUT/front-end.md5")"
} > "$OUT/summary.txt"

say "== summary =="
cat "$OUT/summary.txt"
say "results: $OUT"
