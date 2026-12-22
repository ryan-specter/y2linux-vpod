#!/bin/sh
# Send keys to the game session, DELAY seconds apart, then convert the newest
# frame to $out. usage (VM, root): sh gs-key.sh DELAY OUT.png KEY...
rig=/home/ryan.guest/usbrig; d=$1; out=$2; shift 2
for k in "$@"; do
  case $k in
    [A-Z]) printf '%s' "$k" > $rig/gs-keys.fifo; sleep 0.08; printf '%s' "$(echo $k | tr A-Z a-z)" > $rig/gs-keys.fifo ;;
    *) printf '%s' "$k" > $rig/gs-keys.fifo ;;
  esac
  sleep $d
done
f=$(ls $rig/gs-frames | tail -1); echo "frames $(ls $rig/gs-frames | wc -l) newest $f"
python3 -c "
import sys
d=open('$rig/gs-frames/'+'$f','rb').read()
" 2>/dev/null; cp $rig/gs-frames/$f /tmp/gs-last.ppm; chmod 644 /tmp/gs-last.ppm; cp /tmp/gs-last.ppm "$out"
