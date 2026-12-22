#!/bin/sh
# Run one input sequence against the game session without gaps, so the
# guest's idle backlight timer (about 10 s) cannot swallow the first input.
# usage (VM, root): sh gs-seq.sh OUTDIR TOKEN...
#   wake        Hold on, then off: lights the screen, leaves Hold off
#   s:SECS      sleep
#   sel         Select (one click byte)
#   cap:NAME    copy the newest frame to OUTDIR/NAME.ppm
#   any other   bytes for the key fifo (C/F/B/P/M are sent as press+release)
rig=/home/ryan.guest/usbrig; out=$1; shift
mkdir -p "$out"
for t in "$@"; do
  case $t in
    wake) printf L > $rig/gs-keys.fifo; sleep 0.6; printf U > $rig/gs-keys.fifo; sleep 1.2 ;;
    sel) printf ' ' > $rig/gs-keys.fifo; sleep 1.5 ;;
    s:*) sleep "${t#s:}" ;;
    cap:*) f=$(ls $rig/gs-frames | tail -1); cp "$rig/gs-frames/$f" "$out/${t#cap:}.ppm"; echo "${t#cap:} $f" ;;
    [CFBPM]) printf '%s' "$t" > $rig/gs-keys.fifo; sleep 0.08; printf '%s' "$(echo $t | tr A-Z a-z)" > $rig/gs-keys.fifo; sleep 1.2 ;;
    *) printf '%s' "$t" > $rig/gs-keys.fifo; sleep 1.2 ;;
  esac
done
chmod 644 "$out"/*.ppm 2>/dev/null
