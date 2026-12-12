#!/bin/sh
# Probe the RepriseOS guest on the player: wheel sensitivity, the lock symbol
# and the power-chip reads the guest makes.
#
# Runs on the player. Restarts the front end with the model's read trace on,
# waits for the guest's own screen, then presses one wheel detent, seven more,
# and toggles the hold switch, capturing the panel at each step as a raw
# framebuffer (480x360 BGRA) and copying the traces.
#
#   classic-probe.sh [outdir]
#
# Output: <outdir>/NN-name.raw per step and <outdir>/log.txt with the power
# chip and wheel lines. Convert a raw file with tools/panel-shot's converter or
# any BGRA reader. No manual key press happens; every key comes from the front
# end's test FIFO.
set -u
OUT=${1:-/data/podium/run/probe}
FIFO=/data/podium/run/keys.fifo
LOG=/data/podium/run/runner.log
FB=/dev/fb0
FB_BYTES=691200

mkdir -p "$OUT"
rm -f "$OUT"/*.raw "$OUT"/log.txt

# One panel capture: a straight copy of the scanout the owner sees.
shot() {
    dd if=$FB of="$OUT/$1.raw" bs=$FB_BYTES count=1 2>/dev/null
    printf '%s ' "$1"
}
key() { printf '%s' "$1" > "$FIFO" 2>/dev/null; }
presents() { grep -o "presents [0-9]*" "$LOG" 2>/dev/null | tail -1 | cut -d" " -f2; }

/etc/init.d/S90conduit stop >/dev/null 2>&1
sleep 2
printf 'reprise' > /data/podium/mode
touch /data/podium/autoboot
rm -f "$LOG"
# VPOD_I2C_READS prints every power-chip read with its register, which is how a
# guest that never asks for the battery or the lock bit is told apart from one
# that asks and gets a wrong answer.
VPOD_I2C_READS=1 WHEEL_TRACE=1 setsid /etc/init.d/S90conduit start </dev/null >/tmp/probe-start.log 2>&1 &
sleep 14

# Wait for the guest's own screen: the front end hands the panel over only after
# the guest has painted, so a present count above zero means the guest is up.
i=0
while [ "$(presents)" = "0" ] && [ $i -lt 30 ]; do
    sleep 4
    i=$((i + 1))
done
if [ "$(presents)" = "0" ] || [ -z "$(presents)" ]; then
    echo "no guest frame after $((14 + i * 4)) s"
    exit 1
fi
sleep 6

echo "steps:"
shot 00-menu
key e;      sleep 2; shot 01-one
key eeeeee; sleep 3; shot 02-seven
key L;      sleep 3; shot 03-hold
key U;      sleep 3; shot 04-unhold
echo

{
    echo "== guest time and counters =="
    grep -E "^(st |time: handlers)" "$LOG" | tail -2
    echo "== power chip reads the guest made (register, count) =="
    grep -o "i2c serve dev 0x73 reg 0x[0-9a-f]*" "$LOG" | awk '{print $NF}' | sort | uniq -c | sort -rn | head -20
    echo "== hold and battery frames =="
    grep -iE "hold:|batt" "$LOG" | tail -10
    echo "== wheel packets per key =="
    grep -c "^wheel: key" "$LOG"
    grep "^wheel: key" "$LOG" | head -6
} > "$OUT/log.txt" 2>&1
cat "$OUT/log.txt"
