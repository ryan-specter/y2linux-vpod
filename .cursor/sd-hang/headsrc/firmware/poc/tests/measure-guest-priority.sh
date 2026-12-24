#!/bin/sh
# measure-guest-priority: what a guest loses when the handheld is busy.
#
# Scrolls the guest's menu through the virtual keypad and counts the frames it
# presents, once on an idle player and once with every core occupied. A guest
# that is being starved scrolls fewer rows and presents fewer frames in the
# same window; this is the effect the owner hears as stuttering audio and sees
# as menus that lag behind the wheel.
#
# Run on the player, with a guest already up:
#     tools/measure-guest-priority.sh            (or from the repo:
#     ssh root@<player> sh -s < firmware/poc/tests/measure-guest-priority.sh)
#
# Prints one line per case: presents per second, guest time advanced against
# wall time, and the wheel detents sent. It changes nothing on the player and
# leaves no process behind.
set -u

LOG=/data/podium/run/runner.log
KEYS=/run/iridium/keys
DETENTS=${DETENTS:-30}
STEP=${STEP:-0.2}
# One busy process per core at HOGS=4; more oversubscribes the machine the way
# an automated test suite plus an SSH session does.
HOGS=${HOGS:-4}

field() {   # field PRESENTS|GT: the last value the runtime reported
    case $1 in
    presents) grep -o 'presents [0-9]*' "$LOG" 2>/dev/null | tail -1 | awk '{print $2}' ;;
    gt)       grep -o 'gt=[0-9]*ms' "$LOG" 2>/dev/null | tail -1 | sed 's/[^0-9]//g' ;;
    esac
}
now_cs() { cut -d' ' -f1 /proc/uptime | tr -d '.'; }

run_case() {    # run_case LABEL LOAD(0|1)
    label=$1 load=$2 hogs=""
    if [ "$load" = 1 ]; then
        i=0
        while [ "$i" -lt "$HOGS" ]; do
            yes >/dev/null 2>&1 &
            hogs="$hogs $!"
            i=$((i + 1))
        done
        sleep 1
    fi
    p0=$(field presents) g0=$(field gt) t0=$(now_cs)
    exec 9>"$KEYS" || return 1
    i=0
    while [ "$i" -lt "$DETENTS" ]; do
        printf 'down\n' >&9
        i=$((i + 1))
        sleep "$STEP"
    done
    exec 9>&-
    t1=$(now_cs) p1=$(field presents) g1=$(field gt)
    [ -n "$hogs" ] && kill $hogs 2>/dev/null
    frames=$((p1 - p0)) guest=$((g1 - g0)) wall=$((t1 - t0))
    printf '%s(%d hogs): detents %d, frames %d, wall %d cs, guest %d ms, %.2f fps, guest %.1f%% of wall\n' \
        "$label" "$([ "$load" = 1 ] && echo "$HOGS" || echo 0)" "$DETENTS" "$frames" "$wall" "$guest" \
        "$(awk -v f="$frames" -v w="$wall" 'BEGIN{print w ? f * 100 / w : 0}')" \
        "$(awk -v g="$guest" -v w="$wall" 'BEGIN{print w ? g * 100 / (w * 10) : 0}')"
}

[ -p "$LOG" ] && exit 0     # never a fifo
[ -r "$LOG" ] || { echo "measure-guest-priority: no $LOG (no guest running)" >&2; exit 1; }
[ -w "$KEYS" ] || { echo "measure-guest-priority: no $KEYS (iridium-testkeys not running)" >&2; exit 1; }

run_case idle 0
sleep 1
run_case load 1
