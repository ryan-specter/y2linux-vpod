#!/bin/sh
# One guest-USB session for testing.
#
# The platform USB services pause and the controller goes to the runtime's
# bridge for 60 s, then everything is restored. The log is appended to, never
# cleared: the guest's driver touches the controller at boot, and those lines
# are the ones that matter.
#
# Restoration must happen even if the session dies early: the services stay
# stopped otherwise, and the only way back is a replug. The EXIT trap does
# that, and the rebind retries because the runtime may still hold the
# controller for a moment after the marker is removed.
L=/data/podium/logs/usb-bridge.log
G=/sys/kernel/config/usb_gadget/y2
UDC_FILE=/run/podium-usb.udc
BRIDGE=/run/podium-usb-bridge
[ -e /dev/raw-gadget ] || insmod /data/podium/kmod/raw_gadget.ko

paused=
if [ -x /usr/bin/podium-port ]; then
    # The arbiter remembers what it stopped and resumes exactly that; the
    # local list below is only the fallback for a player without it.
    /usr/bin/podium-port linux-pause >/dev/null 2>&1 || :
else
    for p in /proc/[0-9]*; do
        case "$(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)" in
        *"y2-platform service-daemon"*|*umtprd*)
            kill -STOP "${p#/proc/}" 2>/dev/null && paused="$paused ${p#/proc/}"
            ;;
        esac
    done
fi

restore() {
    trap - EXIT INT TERM
    rm -f "$BRIDGE"
    [ -x /usr/bin/podium-port ] && /usr/bin/podium-port linux-resume >/dev/null 2>&1 || :
    for p in $paused; do kill -CONT "$p" 2>/dev/null || :; done
    # The runtime releases the controller when the marker goes; give it time,
    # then bind, retrying while another service holds it.
    i=0
    while [ "$i" -lt 20 ]; do
        [ -s "$UDC_FILE" ] && cat "$UDC_FILE" > "$G/UDC" 2>/dev/null && break
        sleep 1
        i=$((i + 1))
    done
    echo "-- session over $(date +%s) (udc $(cat "$G/UDC" 2>/dev/null))" >> "$L"
}
trap restore EXIT INT TERM

echo "-- enter $(date +%s)" >> "$L"
cat "$G/UDC" > "$UDC_FILE"
echo "" > "$G/UDC"
: > "$BRIDGE"
sleep 60
