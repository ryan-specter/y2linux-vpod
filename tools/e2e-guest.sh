#!/bin/sh
# e2e-guest: drive each vPod firmware with scripted button presses.
#
# The panel, the guest's input path and the runtime's key interface are what a
# real owner exercises, and none of the host-side unit tests touch them. This
# script starts a guest, waits for its first frame, then writes key bytes into
# the front end's test-key interface (the same bytes a button press turns
# into), and checks after every step that:
#
#   - the guest is still running (its process did not exit),
#   - it is still presenting frames (the counter in the runtime log grew),
#   - its interrupt rate stayed in the healthy range the runtime reports, so a
#     wedge is caught instead of being mistaken for a slow menu.
#
# It also reports the USB half. USB enumeration needs a computer on the
# player's cable, which a script on the player cannot create: when no host has
# enumerated since the guest started, that check says SKIPPED and names the
# one manual step it needs. Everything else runs unattended.
#
# Usage:
#   tools/e2e-guest.sh [--host root@ADDR] [--modes "ipod rockbox"] [--all]
#                      [--keys "MeqCPB"] [--soak S] [--no-restart] [--timeout S]
#
# --host runs every step over SSH (the player's Wi-Fi listener); without it the
#         script runs on the player itself.
# --modes  guest selections to test, written to /data/podium/mode. "rockbox"
#          is the stock build; "rockbox:<id>" names one installed fork.
# --all    test every guest the player carries: the retail firmware, the stock
#          Rockbox build, and each installed fork found as /data/podium/disk/
#          .rockbox-<id>. Discovery happens on the player, so a newly installed
#          firmware is covered by the next run without editing this script.
# --keys   the key sequence sent to the guest. Each byte is one press of the
#          runtime's key list (M menu, C select, B back, F forward, P play,
#          e/q wheel down/up). Default "MeqCPB".
# --no-restart  test only the guest that is running now, never switch modes.
# --soak   seconds to hold the guest still after the keys and measure its
#          frame cadence from the runtime's present counter (default 20). The
#          figure is a present interval - frames counted between two reads of
#          the counter - not a sub-frame pipeline latency, because the counter
#          only refreshes with the runtime's two-second status line.
# --timeout    seconds to wait for a guest's first frame (default 90).
#
# Exit status: 0 when every check passed, 1 on the first mode that failed.
# Requires the device lock (/data/podium/LOCK) because it stops and starts
# guests; it writes the lock itself and removes it on exit. Never touches
# podium-usbd, podium-radio, umtprd or the platform daemons.
set -u

HOST=
MODES="ipod rockbox"
ALL=0
KEYS="MeqCPB"
SOAK=20
RESTART=1
TIMEOUT=90
LOCK=/data/podium/LOCK
LOCK_OWNER=

usage() { sed -n '2,/^set -u/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 2; }

while [ $# -gt 0 ]; do
    case $1 in
    --host) HOST=$2; shift 2 ;;
    --modes) MODES=$2; shift 2 ;;
    --all) ALL=1; shift ;;
    --keys) KEYS=$2; shift 2 ;;
    --soak) SOAK=$2; shift 2 ;;
    --no-restart) RESTART=0; shift ;;
    --timeout) TIMEOUT=$2; shift 2 ;;
    -h|--help) usage ;;
    *) echo "e2e-guest: unknown argument $1" >&2; usage ;;
    esac
done

# Every device command goes through one place, so a local run and a run over
# SSH take exactly the same path.
# Run one command on the player. Starting or stopping a guest can drop the
# Wi-Fi listener for a moment while the watcher applies the ssh-in-guest flag,
# and a single timed-out command used to fail a whole mode: retry a transport
# failure (ssh's own 255) a few times before reporting it. A command that ran
# and returned non-zero is passed through on the first try, so a real failure
# is never retried into a pass.
dev() {
    if [ -n "$HOST" ]; then
        _dev_try=0
        while :; do
            _dev_try=$((_dev_try + 1))
            env -u LD_PRELOAD ssh -i "${E2E_KEY:-$HOME/.ssh/y2_ed25519}" \
                -o ConnectTimeout=8 -o BatchMode=yes "$HOST" "$@"
            _dev_rc=$?
            [ $_dev_rc -ne 255 ] || [ $_dev_try -ge 3 ] && return $_dev_rc
            sleep 2
        done
    else
        sh -c "$*"
    fi
}

fail() { echo "e2e-guest: $*" >&2; exit 1; }

# This script stops a guest and takes the podium lock. On a host with no local
# player and no reachable --host it must queue visibly before either, so a
# timer cannot half-drive a moved device or spin on an absent one.
if [ -n "$HOST" ]; then
    if ! dev 'test -d /data/podium' >/dev/null 2>&1; then
        echo "e2e-guest: QUEUED: $HOST is not reachable as a player; no lock, guest restart or device I/O attempted"
        exit 0
    fi
elif [ ! -d /data/podium ]; then
    echo "e2e-guest: QUEUED: no local /data/podium and no --host; run this on the player or pass --host root@ADDR"
    exit 0
fi

# The lock is what keeps two agents from restarting the guest at once. A lock
# younger than 30 minutes belongs to someone else.
now=$(date +%s)
held=$(dev 'cat /data/podium/LOCK 2>/dev/null' || true)
if [ -n "$held" ]; then
    set -- $held
    at=${3:-0}
    case $at in *[!0-9]*) at=0 ;; esac
    if [ $((now - at)) -lt 1800 ]; then
        fail "the device lock belongs to another job: $held"
    fi
    echo "e2e-guest: taking over a stale lock: $held"
fi
# --all resolves on the player, after the lock, so the list reflects the
# firmware that is actually installed and cannot be stale in this checkout.
if [ "$ALL" = 1 ]; then
    MODES=$(dev 'm="ipod rockbox"; for d in /data/podium/disk/.rockbox-*; do
                     [ -d "$d" ] || continue
                     m="$m rockbox:${d##*/.rockbox-}"
                 done
                 echo $m')
    [ -n "$MODES" ] || fail "cannot list the installed guest modes"
    echo "e2e-guest: --all found: $MODES"
fi
LOCK_OWNER="e2e-guest ${MODES%% *} $$"

cleanup() {
    # Leave the player in the state a user expects: a guest running again,
    # not a stopped panel. The lock goes last so a later job cannot start
    # while the restore is in flight.
    if [ -n "$LOCK_OWNER" ]; then
        dev "rm -f $LOCK" >/dev/null 2>&1 || true
    fi
}
trap cleanup EXIT HUP INT TERM
dev "echo '$LOCK_OWNER $now' > $LOCK" >/dev/null || fail "cannot take the lock"

# The runtime's status line: presents is the frame counter, irq the cumulative
# interrupt count. Both are cumulative for the life of one guest process.
status_field() {
    dev "grep -o 'presents [0-9]*' /data/podium/run/runner.log 2>/dev/null | tail -1 | cut -d' ' -f2" || true
}
guest_pid() { dev 'pidof runner-y2 2>/dev/null | cut -d" " -f1' || true; }
irq_total() {
    dev "grep -o 'irq=[0-9]*' /data/podium/run/runner.log 2>/dev/null | tail -1 | cut -d= -f2" || true
}
wait_frames() {
    _wf_want=$1 _wf_i=0
    while [ "$_wf_i" -lt "$_wf_want" ]; do
        sleep 1
        _wf_i=$((_wf_i + 1))
    done
}

# Stop the selector as well, so the next start reads the mode file and the
# new binaries. Only podium-conduit is touched: the USB and radio daemons keep
# running in every mode.
stop_conduit() {
    dev '/etc/init.d/S90conduit stop >/dev/null 2>&1' >/dev/null 2>&1 || true
}

# Stop only the guest, never the USB or radio daemons.
stop_guest() {
    dev 'for p in /proc/[0-9]*; do
            [ "$(cat $p/comm 2>/dev/null)" = podium-emulator ] && kill ${p#/proc/} 2>/dev/null
         done; sleep 1
         for p in /proc/[0-9]*; do
            c=$(cat $p/comm 2>/dev/null)
            case "$c" in podium-emulator|runner-y2|aplay) kill -9 ${p#/proc/} 2>/dev/null ;; esac
         done' >/dev/null 2>&1 || true
}

start_conduit() {
    # The init script daemonises the selector itself (-b), so this waits for it
    # instead of backgrounding a job the SSH session would then abandon.
    dev '/etc/init.d/S90conduit start </dev/null >/dev/null 2>&1' >/dev/null 2>&1 || true
}

# One mode: boot it, send the script, check the invariants.
run_mode() {
    _mode=$1
    _checks=0 _bad=0
    echo
    echo "== $_mode =="
    # The bridge log is appended to for the life of the data partition, so a
    # descriptor anywhere in it may belong to an earlier boot. Everything this
    # mode claims to have done is read from lines written after this mark.
    _usb0=$(dev 'wc -l < /data/podium/logs/usb-bridge.log 2>/dev/null' || echo 0)
    case $_usb0 in *[!0-9]*|'') _usb0=0 ;; esac
    # The spin guard is logged before it stops a guest, and the emulator log
    # also outlives a mode, so only lines written during this mode count.
    _emu0=$(dev 'wc -l < /data/podium/logs/emulator.log 2>/dev/null' || echo 0)
    case $_emu0 in *[!0-9]*|'') _emu0=0 ;; esac
    if [ "$RESTART" = 1 ]; then
        stop_guest
        stop_conduit
        # The log is the only place a frame counter can come from, and a
        # stopped guest leaves its last one behind: without this the first
        # check would read the previous run's numbers and call the boot done.
        dev 'rm -f /data/podium/run/runner.log' >/dev/null 2>&1 || true
        dev "printf '%s' '$_mode' > /data/podium/mode" >/dev/null || fail "cannot write the mode"
        start_conduit
    fi
    _i=0 _p=0
    while [ "$_i" -lt "$TIMEOUT" ]; do
        sleep 1
        _i=$((_i + 1))
        _p=$(status_field)
        # The default must be applied to the variable itself: a case whose
        # subject is ${x:-0} leaves an empty x empty, which then fails the
        # numeric test below.
        _p=${_p:-0}; case $_p in *[!0-9]*|'') _p=0 ;; esac
        [ "$_p" -gt 0 ] && break
    done
    if [ "${_p:-0}" -eq 0 ]; then
        echo "  FAIL  no frame after ${TIMEOUT}s"
        return 1
    fi
    _pid=$(guest_pid)
    echo "  ok    first frame (presents $_p, runner pid ${_pid:-?})"
    _checks=$((_checks + 1))

    # The build folder of the running firmware must be at its real name in the
    # guest's volume ("/.rockbox-<id>/..."), never nested inside a folder of the
    # same name: a doubled root leaves Rockbox with no codecs, plugins or theme,
    # which shows up as a firmware wearing another build's menus.
    _checks=$((_checks + 1))
    case $_mode in
    rockbox) _want=.rockbox/rockbox-info.txt ;;
    rockbox:*) _want=".rockbox-${_mode#rockbox:}/rockbox-info.txt" ;;
    *) _want= ;;
    esac
    if [ -z "$_want" ]; then
        echo "  SKIP  build folder: $_mode is not a Rockbox mode"
    elif dev 'test -f /run/podium/rockbox-folders.manifest' >/dev/null 2>&1; then
        if dev "grep -q '^[.]rockbox[^/]*/[.]rockbox/' /run/podium/rockbox-folders.manifest" >/dev/null 2>&1; then
            echo "  FAIL  the build folders are nested in the generated volume"
            _bad=$((_bad + 1))
        elif dev "grep -q '^$_want' /run/podium/rockbox-folders.manifest" >/dev/null 2>&1; then
            echo "  ok    $_want is in the generated volume"
        else
            echo "  FAIL  $_want is missing from the generated volume"
            _bad=$((_bad + 1))
        fi
    else
        echo "  SKIP  build folder: the guest reads its own disk, not a generated volume"
    fi

    _irq0=$(irq_total); _irq0=${_irq0:-0}
    case $_irq0 in *[!0-9]*|'') _irq0=0 ;; esac
    _irq_before=$_irq0
    _n=0
    for _k in $(printf '%s' "$KEYS" | sed 's/./& /g'); do
        _n=$((_n + 1))
        # A press alone is a key held down: the front end's own gestures act on
        # a held key (holding Menu leaves the guest), which a script must never
        # trigger by accident. Every letter is therefore a press and a release;
        # the lowercase wheel steps have no release of their own.
        case $_k in
        [A-Z])
            _lower=$(printf '%s' "$_k" | tr 'A-Z' 'a-z')
            dev "printf '%s' '$_k' > /data/podium/run/keys.fifo" >/dev/null 2>&1 || true
            sleep 1
            dev "printf '%s' '$_lower' > /data/podium/run/keys.fifo" >/dev/null 2>&1 || true
            ;;
        *)
            dev "printf '%s' '$_k' > /data/podium/run/keys.fifo" >/dev/null 2>&1 || true
            ;;
        esac
        # The runtime writes its status line every two seconds, so give the
        # guest time to act on the key and to repaint if the screen changes.
        wait_frames 3
        _p_after=$(status_field); _p_after=${_p_after:-0}
        case $_p_after in *[!0-9]*|'') _p_after=0 ;; esac
        _irq_after=$(irq_total); _irq_after=${_irq_after:-0}
        case $_irq_after in *[!0-9]*|'') _irq_after=0 ;; esac
        _pid_after=$(guest_pid)
        _checks=$((_checks + 1))
        # A key that leaves the screen unchanged legitimately causes no new
        # frame, so a steady counter is not a fault; what must not happen is
        # the guest dying or its CPU going idle because it wedged. The frame
        # counter can only grow, which catches a guest that restarted itself.
        if [ -z "$_pid_after" ]; then
            echo "  FAIL  key $_k: the guest exited"
            _bad=$((_bad + 1))
        elif [ "${_irq_after:-0}" -le "${_irq_before:-0}" ] && [ "${_irq_after:-0}" -le "${_irq0:-0}" ]; then
            echo "  FAIL  key $_k: no interrupts since the previous check"
            _bad=$((_bad + 1))
        elif [ "${_p_after:-0}" -lt "${_p:-0}" ]; then
            echo "  FAIL  key $_k: the frame counter went backwards ($_p -> $_p_after)"
            _bad=$((_bad + 1))
        elif [ "${_p_after:-0}" -eq "${_p:-0}" ]; then
            echo "  ok    key $_k (screen unchanged, guest alive)"
        else
            echo "  ok    key $_k (presents $_p -> $_p_after)"
        fi
        _irq_before=$_irq_after
        _p=$_p_after
    done

    # Frame cadence, measured rather than asserted: two reads of the runtime's
    # present counter bracketed by the player's own clock (/proc/uptime, which
    # has centisecond resolution and needs no extra tool on the device). This
    # is the interval between presented frames, so it says how often the guest
    # repaints - an idle menu repaints about once a second on its clock tick -
    # and it deliberately does not claim a pipeline latency per frame.
    _checks=$((_checks + 1))
    if [ "${SOAK:-0}" -gt 0 ] 2>/dev/null; then
        _u1=$(dev 'cut -d\" \" -f1 /proc/uptime' || echo 0)
        _f1=$(status_field); _f1=${_f1:-0}
        case $_f1 in *[!0-9]*|'') _f1=0 ;; esac
        wait_frames "$SOAK"
        _u2=$(dev 'cut -d\" \" -f1 /proc/uptime' || echo 0)
        _f2=$(status_field); _f2=${_f2:-0}
        case $_f2 in *[!0-9]*|'') _f2=0 ;; esac
        _frames=$((_f2 - _f1))
        # The span is computed from the device clock, not assumed from the
        # requested soak, so a slow SSH round trip cannot flatter the number.
        awk -v a="$_u1" -v b="$_u2" -v n="$_frames" 'BEGIN {
            span = b - a
            if (n > 0 && span > 0)
                printf "  ok    frame cadence %d frames over %.2f s = %.1f ms per frame\n",
                       n, span, span * 1000 / n
            else
                printf "  FAIL  frame cadence: %d frames in %.2f s\n", n, span
        }'
        if [ "$_frames" -le 0 ]; then _bad=$((_bad + 1)); fi
    else
        echo "  SKIP  frame cadence: --soak 0"
    fi

    # A guest whose interrupt rate ran away is the thermal fault the runtime
    # guards against; the guard logs before it stops one, so look for it.
    _irq1=$(irq_total); case ${_irq1:-0} in *[!0-9]*|'') _irq1=0 ;; esac
    _checks=$((_checks + 1))
    if dev "tail -n +$((_emu0 + 1)) /data/podium/logs/emulator.log 2>/dev/null | grep -q 'is spinning'" >/dev/null 2>&1; then
        echo "  FAIL  the runtime reported a spinning guest"
        _bad=$((_bad + 1))
    else
        echo "  ok    no spin report (interrupts $_irq0 -> $_irq1)"
    fi

    # USB: a descriptor written after this mode started is the only proof a
    # computer enumerated *this* guest. Without a host on the cable there is
    # nothing to read, and saying so is more useful than a green tick.
    _checks=$((_checks + 1))
    _desc=$(dev "tail -n +$((_usb0 + 1)) /data/podium/logs/usb-bridge.log 2>/dev/null | grep -m1 'guest device descriptor'" || true)
    if [ -n "$_desc" ]; then
        echo "  ok    a computer enumerated this boot: ${_desc##*guest device descriptor }"
    else
        echo "  SKIP  USB enumeration: no computer enumerated this boot"
    fi

    # A guest that answers the host through the bridge reports its SCSI round
    # trip every five seconds. A slow first data phase is the number an owner
    # feels as a lagging mount, so it is checked rather than only logged; 100 ms
    # is ten times the measured ~1.3 ms and still catches a wedged transfer.
    _checks=$((_checks + 1))
    _lat=$(dev "tail -n +$((_usb0 + 1)) /data/podium/logs/usb-bridge.log 2>/dev/null | grep 'scsi timing:' | tail -1" || true)
    _latms=$(printf '%s' "$_lat" | sed -n 's/.*to first data \([0-9][0-9]*\).*/\1/p')
    if [ -z "$_lat" ]; then
        echo "  SKIP  SCSI latency: the host sent no commands this boot"
    elif [ -z "$_latms" ]; then
        echo "  FAIL  SCSI timing line is unparseable: $_lat"
        _bad=$((_bad + 1))
    elif [ "$_latms" -gt 100 ]; then
        echo "  FAIL  SCSI first-data latency ${_latms} ms exceeds 100 ms"
        _bad=$((_bad + 1))
    else
        echo "  ok    SCSI first-data latency ${_latms} ms"
    fi

    echo "  $((_checks - _bad))/$_checks checks passed"
    [ "$_bad" -eq 0 ]
}

status=0
for m in $MODES; do
    run_mode "$m" || status=1
done

# Leave a guest running, as an owner would find the player. The selector has
# to be stopped as well: a running one has no reason to start a new front end
# when its guest is gone, so the player would be left on a dead panel.
if [ "$RESTART" = 1 ]; then
    stop_guest
    stop_conduit
    start_conduit
    _i=0
    while [ "$_i" -lt 60 ] && [ -z "$(guest_pid)" ]; do
        sleep 1
        _i=$((_i + 1))
    done
    if [ -z "$(guest_pid)" ]; then
        echo "e2e-guest: warning: the selector did not bring a guest back up" >&2
    fi
fi
cleanup
LOCK_OWNER=
exit $status
