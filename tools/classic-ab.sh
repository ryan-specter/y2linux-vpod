#!/bin/sh
# A/B the Classic guest against the Video guest, and the check stride against
# itself, on the player, with no manual key press.
#
# Runs on the player. For each arm it restarts the front end with a remembered
# mode, waits for the guest's own frames, drives the wheel from the front end's
# test FIFO at 10 keys/s, and prints the frames, the guest time they took and
# the runner's own instruction counters, so the two guests can be compared on
# the same machine in one line each.
#
#   classic-ab.sh [seconds]
#
# Output goes to /data/podium/logs/ab.txt as well as stdout, because the SSH
# session that starts it can drop while the player keeps running.
set -u
SECS=${1:-20}
OUT=/data/podium/logs/ab.txt
FIFO=/data/podium/run/keys.fifo
LOG=/data/podium/run/runner.log

pres() { grep -o "presents [0-9]*" "$LOG" 2>/dev/null | tail -1 | cut -d" " -f2; }
field() { grep "^st " "$LOG" 2>/dev/null | tail -1 | sed "s/.*$1=\([0-9]*\).*/\1/"; }

# One arm: mode, extra environment for the runner, label.
arm() {
    mode=$1; envs=$2; label=$3
    /etc/init.d/S90conduit stop >/dev/null 2>&1
    sleep 2
    printf '%s' "$mode" > /data/podium/mode
    touch /data/podium/autoboot
    rm -f "$LOG"
    env $envs KEY_LOG=1 setsid /etc/init.d/S90conduit start </dev/null >/tmp/ab-$label.log 2>&1 &
    # The front end hands the panel over only after the guest paints.
    i=0
    while [ "$(pres)" = "0" ] && [ $i -lt 30 ]; do sleep 4; i=$((i + 1)); done
    sleep 4
    p0=$(pres); g0=$(field gt); i0=$(field interp); t0=$(field traps)
    ( exec 3>"$FIFO"; n=0; while [ $n -lt 400 ]; do printf 'e' >&3; n=$((n+1)); sleep 0.10; done ) &
    w=$!
    sleep "$SECS"
    kill $w 2>/dev/null
    p1=$(pres); g1=$(field gt); i1=$(field interp); t1=$(field traps)
    dp=$(( ${p1:-0} - ${p0:-0} )); dg=$(( ${g1:-0} - ${g0:-0} ))
    di=$(( ${i1:-0} - ${i0:-0} )); dt=$(( ${t1:-0} - ${t0:-0} ))
    awk -v l="$label" -v dp="$dp" -v dg="$dg" -v di="$di" -v dt="$dt" \
        'BEGIN{ printf "%-22s frames=%d guest_ms=%d fps=%.1f instr_per_guest_s=%.0f traps_per_s=%.0f\n",
                l, dp, dg, (dg > 0 ? dp*1000/dg : 0), (dg > 0 ? di*1000/dg : 0), (dg > 0 ? dt*1000/dg : 0) }'
    grep "^time: handlers" "$LOG" | tail -1 | cut -c1-190
    grep -c FATAL "$LOG" | sed "s/^/$label FATAL /"
}

{
    echo "== Classic, check stride 64 (default) =="
    arm reprise "" classic-64
    echo "== Classic, check stride 256 =="
    arm reprise "CHECK_INSNS=256" classic-256
    echo "== Video machine (Rockbox 6G), stride 64 =="
    arm rockbox "" video-64
} 2>&1 | tee "$OUT"
