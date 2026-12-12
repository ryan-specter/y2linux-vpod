#!/bin/sh
# Measure the frame rate of the guest that runs under the front end, with no
# manual key press, and print the numbers the mission asks for.
#
# Runs on the player. The front end is started the way a power-on starts it
# (a remembered mode plus /data/podium/autoboot), so the guest comes up past
# the selector by itself. Input goes to the front end's own test FIFO, which
# is the channel its automated tests use: a byte per key, held open here so
# the shell's open/close cost never becomes the limit.
#
#   classic-fps.sh [mode] [seconds]
#
# mode is the word the selector stores (reprise, rockbox, ...); seconds is the
# length of each phase. Prints, per phase, the frames, the guest time they
# took, and the rate; then the last status line and the input latency.
set -u
MODE=${1:-reprise}
SECS=${2:-30}
FIFO=/data/podium/run/keys.fifo
LOG=/data/podium/run/runner.log
EMLOG=/data/podium/logs/emulator.log

pres() { grep -o "presents [0-9]*" "$LOG" 2>/dev/null | tail -1 | cut -d" " -f2; }
gt() { grep "^st " "$LOG" 2>/dev/null | tail -1 | sed "s/.*gt=\([0-9]*\)ms.*/\1/"; }

# One phase: drive the wheel every STEP seconds for SECS seconds, then report.
phase() {
    step=$1
    p0=$(pres); g0=$(gt)
    ( exec 3>"$FIFO"; i=0; while [ $i -lt 400 ]; do printf "e" >&3; i=$((i+1)); sleep "$step"; done ) &
    w=$!
    sleep "$SECS"
    kill $w 2>/dev/null
    wait $w 2>/dev/null
    p1=$(pres); g1=$(gt)
    dg=$(( g1 - g0 )); dp=$(( p1 - p0 ))
    awk -v s="$step" -v dp="$dp" -v dg="$dg" -v p="$p1" -v n="$MODE" \
        'BEGIN{ printf "%s step=%s keys/s=%.0f frames=%d guest_ms=%d fps=%.1f total=%d\n",
                n, s, 1/s, dp, dg, (dg > 0 ? dp*1000/dg : 0), p }'
}

/etc/init.d/S90conduit stop >/dev/null 2>&1
sleep 2
printf '%s' "$MODE" > /data/podium/mode
touch /data/podium/autoboot
rm -f "$LOG"
# KEY_LOG records the time from a key to the present that answers it, which
# says whether a frame costs the guest work or the frame waits on something.
KEY_LOG=1 setsid /etc/init.d/S90conduit start </dev/null >/tmp/cfps-start.log 2>&1 &
sleep 16
if ! pidof runner-y2 >/dev/null 2>&1; then
    echo "$MODE: no guest started; see /data/podium/logs/conduit.log"
    exit 1
fi
echo "$MODE: guest up (pid $(pidof runner-y2)), no key pressed by a person"
phase 0.50
phase 0.25
phase 0.10
grep "^st " "$LOG" | tail -1 | cut -c1-210
grep "^time: handlers" "$LOG" | tail -1 | cut -c1-210
echo "input latency (key to present):"
grep -o "key: present [0-9]* ms" "$LOG" | tail -12
grep -c "key: present" "$LOG" | sed "s/^/key: present lines /"
grep -o "presents [0-9]*" "$LOG" | tail -1
grep "present: totals" "$EMLOG" | tail -1
grep -c FATAL "$LOG" | sed "s/^/FATAL /"
