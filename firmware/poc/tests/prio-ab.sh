#!/bin/sh
# prio-ab: how the guest behaves with and without its scheduling priority.
#
# Boots Rockbox, plays a track, then runs a load that stands in for real work
# on the handheld (oversubscribed CPU, a disk write, a filesystem scan, three
# panel reads and a file copy over SSH, which is what an automated test does),
# and reports the largest audio gap and any dropped samples the runtime saw.
#
#     prio-ab.sh new      the deployed defaults
#     prio-ab.sh old      PODIUM_GUEST_PRIO=0, RUNNER_CPU=0, RUNNER_NICE=0
#
# Prints one line. Changes nothing except the running guest.
set -u
mode=${1:-new}
case $mode in
old) env_extra="PODIUM_GUEST_PRIO=0 RUNNER_CPU=0 RUNNER_NICE=0" ;;
new) env_extra="" ;;
*) echo "usage: $0 new|old" >&2; exit 2 ;;
esac

KEYS=/run/iridium/keys
LOG=/data/podium/run/runner.log

p=$(pidof podium-emulator); [ -n "$p" ] && kill $p
sleep 3
setsid env PODIUM_MODE=rockbox $env_extra /usr/bin/podium-emulator /dev/fb0 \
    </dev/null >/data/podium/logs/emulator-manual.log 2>&1 &
sleep 26
# Files > Music > the first track.
exec 9>"$KEYS"
printf 'enter\n' >&9; sleep 1.5
printf 'down\n'  >&9; sleep 0.6
printf 'enter\n' >&9; sleep 1.5
printf 'enter\n' >&9; sleep 4
exec 9>&-

n0=$(wc -l < "$LOG")
i=0; hogs=""
while [ $i -lt 12 ]; do yes >/dev/null 2>&1 & hogs="$hogs $!"; i=$((i + 1)); done
dd if=/dev/zero of=/data/podium/ab-io.tmp bs=64k count=800 2>/dev/null & d=$!
find / -xdev -type f >/dev/null 2>&1 & f=$!
# The automated-test shape of the load: three framebuffer reads and a copy.
( i=0; while [ $i -lt 3 ]; do dd if=/dev/fb0 of=/dev/null bs=64k count=11 2>/dev/null; i=$((i+1)); sleep 5; done ) & s=$!
dd if=/data/podium/guest/osos.bin of=/data/podium/ab-copy.tmp bs=64k count=80 2>/dev/null & c=$!
sleep 22
kill $hogs $d $f $s $c 2>/dev/null
rm -f /data/podium/ab-io.tmp /data/podium/ab-copy.tmp

tail -n +$n0 "$LOG" | grep -o 'audio [0-9]* KB ([0-9]* KB lost, gap [0-9]* ms)' > /tmp/ab-audio.txt
# A gap over 400 ms is the guest not writing at all (the track ended or the
# sink restarted), not a scheduling delay: count those separately so the worst
# scheduling gap is not read as audio broken for a second and a half.
printf '%s: samples %d, max gap %s ms, stops %s, lost %s KB\n' "$mode" \
    "$(wc -l < /tmp/ab-audio.txt)" \
    "$(awk -F'gap ' '{split($2,a," ms"); if (a[1]+0>m && a[1]+0<=400) m=a[1]+0} END {print m+0}' /tmp/ab-audio.txt)" \
    "$(awk -F'gap ' '{split($2,a," ms"); if (a[1]+0>400) n++} END {print n+0}' /tmp/ab-audio.txt)" \
    "$(grep -o '[0-9]* KB lost' /tmp/ab-audio.txt | awk '{s+=$1} END {print s+0}')"
