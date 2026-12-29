#!/bin/sh
# test-usbd-guest: the guest-session policy leaves a live guest alone.
#
# Why: when a computer is on the cable and the guest's own USB stack does not
# answer, the daemon used to stop the guest and hand the drive to Linux's disk
# mode. That cold-boots the guest, so the selector repaints over the firmware
# and the firmware starts again - the Iridium menu flashing on and off during
# a USB session. The guest's frame counter is the evidence that separates a
# healthy guest with a USB fault from a guest that never got anywhere, and it
# is what decides the fallback. This test runs the daemon's own helpers and
# its own guest_session, with the runtime and the bridge stubbed.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
src=$here/../podium-usbd
fail() { echo "FAIL: $*" >&2; exit 1; }

# Exactly the code the daemon runs, not a copy: the marked block and the
# session function are extracted from the installed script.
sed -n '/^# >>> guest-frames/,/^# <<< guest-frames/p' "$src" > "$tmp/frames.sh"
awk '/^guest_session\(\) \{/ { p = 1 } p { print } p && /^\}$/ { exit }' "$src" > "$tmp/session.sh"
[ -s "$tmp/frames.sh" ] || fail "the frame helpers are not marked in podium-usbd"
grep -q 'session_frames0' "$tmp/session.sh" || fail "guest_session does not read the frame counter"

export PODIUM_GUEST_LOG=$tmp/runner.log
# shellcheck disable=SC1090
. "$tmp/frames.sh"

frames() { echo "runner: clock 1000 presents $1" >> "$PODIUM_GUEST_LOG"; }

[ "$(guest_presents)" = 0 ] || fail "a missing log must read as 0 frames"
frames 12
[ "$(guest_presents)" = 12 ] || fail "the newest presents value was not read"
session_frames0=12
guest_presenting && fail "an unchanged counter must not count as presenting"
frames 13
guest_presenting || fail "a new frame must count as presenting"

# guest_presents runs on every 1 s poll: it reads the log tail, not the whole
# file. A counter more than 16 KB before the end is out of scope by design.
: > "$PODIUM_GUEST_LOG"
frames 42
i=0
while [ "$i" -lt 400 ]; do
    echo "runner: pad .............................................................." >> "$PODIUM_GUEST_LOG"
    i=$((i + 1))
done
[ "$(guest_presents)" = 0 ] || fail "guest_presents scanned past the bounded log tail"
frames 12
[ "$(guest_presents)" = 12 ] || fail "guest_presents did not read the newest tail line"

# ---- the cable-switch hint ----
# A killed suite can leave the run-time cable switch off; the daemon must name
# it at a bridge timeout, and must stay silent for any other value.
sed -n '/^# >>> cable-switch/,/^# <<< cable-switch/p' "$src" > "$tmp/cable.sh"
[ -s "$tmp/cable.sh" ] || fail "the cable-switch helper is not marked in podium-usbd"
CABLE_SWITCH=$tmp/sim
log() { echo "$*" >> "$tmp/log"; }
# shellcheck disable=SC1090
. "$tmp/cable.sh"
: > "$tmp/log"; printf 0 > "$tmp/sim"
cable_switch_hint
grep -q '=0 keeps the guest' "$tmp/log" || fail "an off cable switch was not named at a bridge timeout"
: > "$tmp/log"; printf 1 > "$tmp/sim"
cable_switch_hint
[ ! -s "$tmp/log" ] || fail "a present-cable switch was reported as the cause"
: > "$tmp/log"; : > "$tmp/sim"
cable_switch_hint
[ ! -s "$tmp/log" ] || fail "an empty cable switch was reported as the cause"
: > "$tmp/log"; rm -f "$tmp/sim"
cable_switch_hint
[ ! -s "$tmp/log" ] || fail "a missing cable switch was reported as the cause"

# ---- enter_guest timeout must not rebind Linux's gadget ----
grep -q 'the guest keeps the port (no Linux rebind)' "$src" ||
    fail "enter_guest must log keeping the port on a bridge timeout"
awk '/^enter_guest\(\) \{/,/^}$/' "$src" > "$tmp/enter.sh"
[ -s "$tmp/enter.sh" ] || fail "enter_guest was not extracted from podium-usbd"
grep -q 'if guest_running; then' "$tmp/enter.sh" ||
    fail "enter_guest must branch on guest_running at bridge timeout"
awk '/if guest_running; then/,/^[[:space:]]*fi$/ { if (/leave_guest/) exit 1 }' "$tmp/enter.sh" ||
    fail "leave_guest must not run when guest_running on bridge timeout"

# A guest waiting on a cable edge (the bridge logged no RUN after the cable)
# gets one 3 s pull of the switch per bridge session, and the switch comes
# back as it was; before that line, and a second time, nothing is pulled.
BRIDGE_LOG=$tmp/bridge.log
since_enter() { cat "$BRIDGE_LOG"; }
sleep() { cat "$CABLE_SWITCH" >> "$tmp/pulse" 2>/dev/null || echo gone >> "$tmp/pulse"; }
printf '%s\n' "-- enter 1" "2 the guest's USB controller is on musb (high speed); cable in" > "$BRIDGE_LOG"
: > "$tmp/pulse"; printf 1 > "$tmp/sim"
rerun_stuck_guest && fail "a guest still inside its 20 s window got a cable pulse"
[ ! -s "$tmp/pulse" ] || fail "the switch moved before the bridge reported no RUN"
echo "22 no USBCMD.RUN from the guest 20 s after the cable; the computer cannot enumerate" >> "$BRIDGE_LOG"
rerun_stuck_guest || fail "a guest waiting on a cable edge got no pulse"
grep -qx 0 "$tmp/pulse" || fail "the pulse did not pull the cable switch"
[ "$(cat "$tmp/sim")" = 1 ] || fail "the pulse did not put the cable switch back"
grep -q "pulling the cable switch" "$tmp/log" || fail "the pulse was not logged"
: > "$tmp/pulse"
rerun_stuck_guest && fail "a second pulse in the same bridge session"
[ ! -s "$tmp/pulse" ] || fail "the switch moved twice in one bridge session"
rm -f "$tmp/sim"
printf '%s\n' "-- enter 30" "52 no USBCMD.RUN from the guest 20 s after the cable" > "$BRIDGE_LOG"
rerun_stuck_guest || fail "a new bridge session got no pulse"

# A process outside the runner that still holds /dev/raw-gadget is named; the
# runner and its children are not, and other descriptors are ignored.
proc=$tmp/proc
mkproc() { mkdir -p "$proc/$1/fd"; echo "$2" > "$proc/$1/comm"; printf '%s\0' "$2" -n > "$proc/$1/cmdline"; printf 'Name:\t%s\nPPid:\t%s\n' "$2" "$3" > "$proc/$1/status"; ln -s "$4" "$proc/$1/fd/12"; }
mkproc 10989 runner-y2 1 /dev/raw-gadget
mkproc 11390 arecord 10989 /dev/raw-gadget
mkproc 16758 ntpd 1 /dev/raw-gadget
mkproc 200 sh 1 /dev/null
pidof() { [ "$1" = runner-y2 ] && echo 10989; }
strays=$(PROC_ROOT=$proc raw_gadget_strays)
[ "$strays" = "ntpd -n (pid 16758, parent 1)" ] || fail "raw-gadget holders: got '$strays'"
pidof() { return 1; }
strays=$(PROC_ROOT=$proc raw_gadget_strays | wc -l | tr -d ' ')
[ "$strays" = 3 ] || fail "with no runner, every holder is a stray: got $strays"
unset -f pidof
[ ! -e "$tmp/sim" ] || fail "the pulse left a cable switch where there was none"
sleep() { :; }

# ---- the policy, with the runtime and bridge stubbed ----
BRIDGE=$tmp/bridge
CONNECT_NOW=$tmp/connect-now
LINUX_DISK=$tmp/linux-disk
present_mode() { echo computer; }
enter() { echo "$1" >> "$tmp/enter"; return 0; }
: > "$BRIDGE"
vbus() { return 0; }          # a computer stays on the cable
usb_host_attached() { return 0; }   # and its port is a data host
bridge_up() { return 1; }     # its stack never reaches RUN in this test
retired() { return 1; }
since_enter() { :; }          # no bridge log lines
recent_enter() { :; }         # and no recent refusal lines
still_linux_disk() { echo "$1" >> "$tmp/fallback"; }
enters=0
enter_guest() { enters=$((enters + 1)); return 0; }
leave_guest() { :; }
want_guest_bridge() { return 0; }   # the owner has not handed the port to Linux
log() { echo "$*" >> "$tmp/log"; }  # the daemon's log file is not this test's
count=0
guest_running() { count=$((count + 1)); [ "$count" -lt 60 ]; }
sleep() { :; }
# shellcheck disable=SC1090
. "$tmp/session.sh"

# A guest that draws nothing and never answers still gets the fallback.
: > "$PODIUM_GUEST_LOG"
: > "$tmp/fallback"
count=0
guest_session ipod || fail "the session returned nonzero"
grep -q "did not answer" "$tmp/fallback" || fail "an unresponsive guest must fall back"

# A guest that is drawing keeps its session, even with no answer and with the
# computer resetting the port: no fallback, so no cold boot and no repainted
# selector.
i=0
sleep() { i=$((i + 1)); echo "runner: clock 1000 presents $((100 + i))" >> "$PODIUM_GUEST_LOG"; }
frames 100
: > "$tmp/fallback"
count=0
guest_session ipod || fail "the session returned nonzero while drawing"
[ ! -s "$tmp/fallback" ] || fail "a drawing guest was handed to Linux's disk mode: $(cat "$tmp/fallback")"

# A still screen is not a dead guest: the iPod's own connected notice does not
# animate. Once the guest has drawn a frame, the 45 s deadline must not
# cold-boot it just because the counter stopped moving.
frames 100
sleep() { :; }
: > "$tmp/fallback"
count=0
guest_session ipod || fail "the session returned nonzero with a still screen"
[ ! -s "$tmp/fallback" ] || fail "a still but drawn guest was handed to Linux's disk mode: $(cat "$tmp/fallback")"

# A guest whose disk interface cannot be mapped is not stopped either. Its
# screen is live, and the owner can choose the USB connection in the Quick
# Menu; stopping it here is what repainted the selector over the firmware.
since_enter() { echo "cfg drop: the guest's mass-storage interface cannot be served; the computer will see no disk"; }
: > "$tmp/fallback"; : > "$tmp/log"
frames 101
count=0
guest_session ipod || fail "the session returned nonzero after a dropped disk interface"
[ ! -s "$tmp/fallback" ] || fail "a drawing guest with a dropped disk interface was handed to Linux's disk"
grep -q "keeps the port until it exits" "$tmp/log" ||
    fail "the kept session was not reported"

# A mid-session plug-in: the computer leaves (the runtime's bridge stops and
# removes its request) while the guest keeps running, then a cable comes back.
# The guest owns the port, so the session must keep it and offer it again; it
# used to end with the bridge, and a cable plugged in later then had to pass
# the whole main-loop gauntlet again - the 2026-12-04 report that a guest
# booted without a cable was never picked up.
: > "$tmp/log"; : > "$BRIDGE"; : > "$tmp/charge_error"; enters=0
hp=0
vbus() { return 0; }             # power stays on the cable throughout
usb_host_attached() { [ "$hp" -ge 8 ]; }  # charge-only until the data host returns
sleep() { :; }
guest_running() {
    hp=$((hp + 1))
    [ "$hp" = 2 ] && rm -f "$BRIDGE"
    if [ "$hp" -ge 3 ] && [ "$hp" -lt 8 ] && [ -e "$BRIDGE" ]; then
        echo "request while charge-only at hp=$hp" >> "$tmp/charge_error"
    fi
    [ "$hp" -lt 30 ]
}
count=0
guest_session ipod || fail "the session returned nonzero across a replug"
[ ! -s "$tmp/charge_error" ] ||
    fail "a charge-only cable created a bridge request: $(cat "$tmp/charge_error")"
[ -e "$BRIDGE" ] || fail "the session did not offer the port again after a replug"
[ "$enters" = 1 ] || fail "the guest restarted across the runtime USB transition ($enters)"
grep -q "the computer left; the guest keeps the port" "$tmp/log" ||
    fail "the computer's departure was not reported"
grep -q "a computer is back" "$tmp/log" ||
    fail "the return of a computer was not offered to the guest"

# ---- the recent-session window ----
# Only bridge-log lines with a timestamp inside the window count. Old reset
# and sense lines from a mount that finished minutes ago must not trigger a
# refusal when the cable is pulled.
sed -n '/^# >>> recent/,/^# <<< recent/p' "$src" > "$tmp/recent.sh"
[ -s "$tmp/recent.sh" ] || fail "the recent-session window is not marked in podium-usbd"
since_enter() {
    echo "$(( $(date +%s) - 600 )) bridge: bus reset"
    echo "sense key 2 asc 04 ascq 01"
}
# shellcheck disable=SC1090
. "$tmp/recent.sh"
recent_enter 15 | grep -q "bus reset" && fail "an old reset line stayed in the recent window"
recent_enter 15 | grep -q "ascq" && fail "an untimestamped sense line stayed in the recent window"
now=$(date +%s)
since_enter() {
    echo "$now bridge: bus reset"
    echo "$((now - 600)) bridge: bus reset"
}
[ "$(recent_enter 15 | wc -l | tr -d ' ')" = 1 ] || fail "the recent window did not keep only the new line"

# ---- refusal gating ----
# Recent reset and sense lines with no data host on the port must not fire the
# refusal rule: on 2026-12-20 the unplug itself added resets and re-created
# the bridge request while the cable was out.
: > "$tmp/log"; : > "$BRIDGE"; frames 100; enters=0
recent_enter() {
    for _ in 1 2 3 4; do echo "$now bridge: bus reset"; done
    echo "$now SCSI sense key 2 asc 04 ascq 01"
}
usb_host_attached() { return 1; }
sleep() { :; }
count=0
guest_running() { count=$((count + 1)); [ "$count" = 2 ] && rm -f "$BRIDGE"; [ "$count" -lt 60 ]; }
guest_session ipod || fail "the session returned nonzero with no data host"
[ ! -e "$BRIDGE" ] || fail "a refusal re-created the bridge request with no data host"
grep -q "re-announcing" "$tmp/log" && fail "a refusal fired with no data host"

# With a data host and recent lines the refusal is logged once, the guest
# keeps the port and the bridge request is left alone: recreating it wedged
# the guest bridge on the Y2 (RUN EINVAL until the guest restarted).
: > "$tmp/log"; : > "$BRIDGE"; count=0
usb_host_attached() { return 0; }
guest_running() { count=$((count + 1)); [ "$count" -lt 60 ]; }
guest_session ipod || fail "the session returned nonzero on a real refusal"
[ -e "$BRIDGE" ] || fail "the refusal removed the bridge request"
grep -q "the guest's USB refused the computer's disk commands" "$tmp/log" ||
    fail "the real refusal was not logged"
grep -q "re-announcing" "$tmp/log" && fail "the refusal re-announced the guest's USB"

# ---- host eject waits for a replug ----
# A host reclassification with power, then nine unpowered polls and recovery,
# must not undo an eject. Only ten consecutive unpowered polls count.
: > "$tmp/log"; : > "$BRIDGE"; : > "$tmp/eject_error"; enters=0
frames 100
since_enter() { echo "guest cleared USBCMD.RUN (eject); stopping bridge"; }
recent_enter() { echo "guest cleared USBCMD.RUN (eject); stopping bridge"; }
hp=0
vbus() { [ "$hp" -lt 7 ] || [ "$hp" = 16 ] || [ "$hp" -ge 27 ]; }
usb_host_attached() { vbus && { [ "$hp" -lt 3 ] || [ "$hp" -ge 6 ]; }; }
guest_running() {
    hp=$((hp + 1))
    [ "$hp" = 2 ] && rm -f "$BRIDGE"
    if [ "$hp" -ge 3 ] && [ "$hp" -le 27 ] && [ -e "$BRIDGE" ]; then
        echo "request before replug at hp=$hp" >> "$tmp/eject_error"
    fi
    [ "$hp" -lt 29 ]
}
count=0
guest_session ipod || fail "the session returned nonzero across an eject"
vbus() { return 0; }
[ ! -s "$tmp/eject_error" ] || fail "the bridge was offered before a replug: $(cat "$tmp/eject_error")"
[ -e "$BRIDGE" ] || fail "the bridge was not offered after the replug"
grep -q "computer ejected the disk" "$tmp/log" || fail "the host eject was not reported"
[ "$(grep -c 'the cable is out' "$tmp/log")" = 1 ] || fail "expected one confirmed cable-out"

# The same wait with the daemon's real recent_enter over a bridge log in the
# runner's own format. The 2026-12-28 12:42 Y2 regression was string drift
# between the two: the daemon matched "computer ejected the disk (START STOP
# UNIT)" while the runner logged the LoEj/Start fields, so the eject was not
# recognized and the guest's USB was offered straight back to the computer
# (the vPod reconnected and stayed on its USB screen). Every runner line the
# daemon matches must pass the real timestamped window.
for eject_line in \
    "computer ejected the disk (START STOP UNIT LoEj 1 Start 0)" \
    "computer ejected the disk (START STOP UNIT LoEj 0 Start 0)" \
    "guest cleared USBCMD.RUN (eject); stopping bridge"; do
    BRIDGE_LOG=$tmp/bridge-eject.log
    printf '%s\n' "-- enter $(date +%s)" "$(date +%s) $eject_line" > "$BRIDGE_LOG"
    since_enter() { cat "$BRIDGE_LOG"; }
    # shellcheck disable=SC1090
    . "$tmp/recent.sh"
    : > "$tmp/log"; : > "$BRIDGE"; : > "$tmp/eject_error"; enters=0
    frames 100
    hp=0
    vbus() { [ "$hp" -lt 6 ] || [ "$hp" -ge 16 ]; }
    usb_host_attached() { vbus; }
    guest_running() {
        hp=$((hp + 1))
        [ "$hp" = 2 ] && rm -f "$BRIDGE"
        if [ "$hp" -ge 3 ] && [ "$hp" -lt 16 ] && [ -e "$BRIDGE" ]; then
            echo "request before replug at hp=$hp (line: $eject_line)" >> "$tmp/eject_error"
        fi
        [ "$hp" -lt 20 ]
    }
    count=0
    guest_session ipod || fail "the session returned nonzero across a real-log eject"
    vbus() { return 0; }
    [ ! -s "$tmp/eject_error" ] ||
        fail "the bridge was offered before a replug after: $eject_line: $(cat "$tmp/eject_error")"
    grep -q "the computer ejected the disk; the guest keeps the port" "$tmp/log" ||
        fail "the runner's eject line was not recognized: $eject_line"
    [ -e "$BRIDGE" ] || fail "the bridge was not offered after the replug: $eject_line"
done

# ---- Connect now ----
# Quick Menu > USB > Connect now writes $CONNECT_NOW. After an eject the
# disk waits for the cable to come out; Connect now must forget that wait
# and offer the guest's USB again with the cable still in place.
: > "$tmp/log"; : > "$BRIDGE"; rm -f "$CONNECT_NOW"; : > "$tmp/cn_error"; enters=0
frames 100
since_enter() { :; }
recent_enter() { echo "guest cleared USBCMD.RUN (eject); stopping bridge"; }
usb_host_attached() { return 0; }
hp=0
guest_running() {
    hp=$((hp + 1))
    [ "$hp" = 2 ] && rm -f "$BRIDGE"
    [ "$hp" = 6 ] && : > "$CONNECT_NOW"
    if [ "$hp" -ge 3 ] && [ "$hp" -lt 6 ] && [ -e "$BRIDGE" ]; then
        echo "request during the eject wait at hp=$hp" >> "$tmp/cn_error"
    fi
    [ "$hp" -lt 12 ]
}
count=0
# Record the cable switch each time the session waits: the guest must see the
# cable go out (0) during Connect now, and the switch must be gone afterwards.
rm -f "$CABLE_SWITCH"; : > "$tmp/pulse"
sleep() { cat "$CABLE_SWITCH" >> "$tmp/pulse" 2>/dev/null || :; }
guest_session ipod || fail "the session returned nonzero across Connect now"
sleep() { :; }
grep -qx 0 "$tmp/pulse" || fail "Connect now did not pull the guest's cable (an ejected guest needs a cable edge)"
[ ! -e "$CABLE_SWITCH" ] || fail "Connect now left the cable switch behind: $(cat "$CABLE_SWITCH")"
[ ! -s "$tmp/cn_error" ] || fail "the bridge was offered before Connect now: $(cat "$tmp/cn_error")"
grep -q "computer ejected the disk" "$tmp/log" ||
    fail "the eject before Connect now was not reported"
[ -e "$BRIDGE" ] || fail "Connect now did not offer the guest's USB after an eject"
grep -q "Connect now: presenting the guest's USB to the computer again" "$tmp/log" ||
    fail "Connect now was not reported"
[ ! -e "$CONNECT_NOW" ] || fail "the Connect now request was not consumed"

# With no data host on the cable, Connect now says so and keeps the bridge.
: > "$tmp/log"; : > "$BRIDGE"; rm -f "$CONNECT_NOW"
usb_host_attached() { return 1; }
hp=0
guest_running() {
    hp=$((hp + 1))
    [ "$hp" = 2 ] && : > "$CONNECT_NOW"
    [ "$hp" -lt 5 ]
}
count=0
guest_session ipod || fail "the session returned nonzero with a charger on the cable"
grep -q "Connect now: no computer on the cable" "$tmp/log" ||
    fail "Connect now with a charger was not reported"
[ -e "$BRIDGE" ] || fail "Connect now with a charger dropped the bridge"

# With the bridge already up, Connect now must withdraw the request for at
# least one poll tick before offering it again; removed and re-created in
# the same pass, the bridge never disconnects the old session.
: > "$tmp/log"; : > "$BRIDGE"; rm -f "$CONNECT_NOW" "$tmp/gap"
usb_host_attached() { return 0; }
hp=0
guest_running() {
    hp=$((hp + 1))
    [ "$hp" = 2 ] && : > "$CONNECT_NOW"
    [ "$hp" = 3 ] && [ ! -e "$BRIDGE" ] && echo gap > "$tmp/gap"
    [ "$hp" -lt 8 ]
}
count=0
guest_session ipod || fail "the session returned nonzero across Connect now on a live bridge"
[ -s "$tmp/gap" ] || fail "Connect now did not withdraw the bridge request"
[ -e "$BRIDGE" ] || fail "Connect now did not offer the guest's USB again"

# ---- Alternative USB mode selected during a session ----
# Quick Menu > USB > Mode writes $LINUX_DISK. An active session must end,
# stop the guest and enter Linux disk mode at once, not wait for a replug.
: > "$tmp/log"; : > "$BRIDGE"; : > "$tmp/enter"; rm -f "$LINUX_DISK" "$CONNECT_NOW"
frames 100
since_enter() { :; }
recent_enter() { :; }
usb_host_attached() { return 0; }
want_guest_bridge() { [ ! -e "$LINUX_DISK" ]; }
leave_guest() { rm -f "$BRIDGE"; }
enter() { echo "$1" >> "$tmp/enter"; return 0; }
hp=0
guest_running() {
    hp=$((hp + 1))
    [ "$hp" = 2 ] && : > "$LINUX_DISK"
    [ "$hp" -lt 6 ]
}
count=0
in_disk=0
guest_session ipod || fail "the session returned nonzero on the mode switch"
[ "$(cat "$tmp/enter")" = ipod ] ||
    fail "Alternative mode did not enter disk mode: $(cat "$tmp/enter")"
[ "$in_disk" = 1 ] || fail "disk mode was not recorded after Alternative mode"
[ ! -e "$BRIDGE" ] || fail "the guest bridge request stayed after entering disk mode"
rm -f "$LINUX_DISK"
want_guest_bridge() { return 0; }
leave_guest() { :; }

# ---- bridge start wait ----
[ "$(grep -c 'for _ in $(seq 1 180)' "$src")" = 1 ] || fail "the bridge start wait is not 180 s"

# ---- loop with a data host that leaves and comes back ----
: > "$tmp/log"; : > "$BRIDGE"; : > "$tmp/charge_error"
since_enter() { :; }
recent_enter() { :; }
usb_host_attached() { [ "$hp" -ge 8 ]; }
hp=0
guest_running() {
    hp=$((hp + 1))
    [ "$hp" = 2 ] && rm -f "$BRIDGE"
    if [ "$hp" -ge 3 ] && [ "$hp" -lt 8 ] && [ -e "$BRIDGE" ]; then
        echo "request while charge-only at hp=$hp" >> "$tmp/charge_error"
    fi
    [ "$hp" -lt 30 ]
}
count=0
guest_session ipod || fail "the session returned nonzero on the second replug"
[ ! -s "$tmp/charge_error" ] || fail "a charge-only cable created a bridge request after the eject test: $(cat "$tmp/charge_error")"
[ -e "$BRIDGE" ] || fail "the session did not offer the port again after the second replug"

# ---- Connect now in Alternative mode after an eject ----
# The guest keeps running after the eject, so the main loop used to see
# guest_running and never consume the request. The action helper must name the
# disk export and the main loop must treat it like a new plug-in.
sed -n '/^# >>> connect-now/,/^# <<< connect-now/p' "$src" > "$tmp/cn.sh"
[ -s "$tmp/cn.sh" ] || fail "the Connect now helper is not marked in podium-usbd"
# shellcheck disable=SC1090
. "$tmp/cn.sh"
in_disk=0
guest_running() { return 0; }
usb_host_attached() { return 0; }
: > "$CONNECT_NOW"; : > "$LINUX_DISK"
[ "$(connect_now_action)" = disk ] || fail "Alternative mode after an eject did not ask for the disk"
usb_host_attached() { return 1; }
[ "$(connect_now_action)" = charger ] || fail "Connect now with a charger did not report no host"
usb_host_attached() { return 0; }
rm -f "$LINUX_DISK"
[ "$(connect_now_action)" = session ] || fail "default mode did not leave Connect now to the session"
rm -f "$CONNECT_NOW"
guest_running() { return 1; }
[ "$(connect_now_action)" = none ] || fail "no request must be a no-op"
: > "$CONNECT_NOW"
[ "$(connect_now_action)" = player ] || fail "Connect now outside a guest did not present the player"
rm -f "$CONNECT_NOW"

# The loop consumes it and sets host_plugged so the Alternative-mode block
# runs with the cable still attached.
grep -q 'connect_now_action' "$src" || fail "the main loop does not call the Connect now helper"
grep -q 'connect_now_plug=1' "$src" || fail "Connect now does not mark a new plug-in for Alternative mode"

# Exercise the actual claim, 180 s wait, session and release against a fake
# controller. A late RUN arrives after the old 45 s no-frame deadline too.
sed -n -e '/^enter_guest() {/,/^}/p' -e '/^leave_guest() {/,/^}/p' "$src" |
    sed 's|/dev/raw-gadget|"$tmp/raw-gadget"|g; s|/run/podium-usb\.|"$tmp"/podium-usb.|g' > "$tmp/claim.sh"
# shellcheck disable=SC1090
. "$tmp/claim.sh"
GADGET=$tmp
: > "$tmp/raw-gadget"
rm -f "$BRIDGE"
port_check() { :; }
port_claim() { :; }
port_release() { echo "release $1" >> "$tmp/actions"; }
port_do() { echo "$1" >> "$tmp/actions"; }
mark_session() { :; }
start_iap() { echo "start $ticks" >> "$tmp/actions"; }
stop_iap() { :; }
rerun_stuck_guest() { :; }
raw_gadget_strays() { :; }
guest_presents() { echo 0; }
still_linux_disk() { fail "Linux disk fallback during bridge startup"; }
enter() { fail "disk export during bridge startup"; }
# Tick zero means the guest exits four seconds into the initial wait.
guest_running() {
    if [ "$stop_tick" = 0 ]; then [ "$seconds" -lt 4 ]
    else [ "$ticks" -lt "$stop_tick" ]; fi
}
bridge_up() { [ "$ticks" -ge 226 ]; }
sleep() {
    case "$1" in
        1) seconds=$((seconds + 1)) ;;
        0.2) ticks=$((ticks + 1)) ;;
        0.5) guest_running && fail "Linux rebound while the guest was live"; return 0 ;;
        *) fail "unexpected wait: $1" ;;
    esac
    read -r bound < "$GADGET/UDC"
    [ -e "$BRIDGE" ] && [ -z "$bound" ] || fail "lost the pending guest request"
    [ "$ticks" -le "$stop_tick" ] || fail "session did not notice the guest stopping"
}
for stop_tick in 227 3 0; do
    seconds=0; ticks=0
    : > "$tmp/log"; : > "$tmp/actions"
    echo controller > "$GADGET/UDC"
    if [ "$stop_tick" != 0 ]; then
        guest_session ipod || fail "timeout abandoned the pending request"
        [ "$seconds" = 180 ] && [ "$ticks" = "$stop_tick" ] || fail "late RUN was not monitored"
        grep -q "guest keeps the port (no Linux rebind)" "$tmp/log" || fail "timeout not reported"
    else
        guest_session ipod && fail "a stopped guest entered the session"
        [ "$seconds" = 4 ] || fail "waited for a stopped guest"
    fi
    if [ "$stop_tick" = 227 ]; then
        [ "$(grep '^start ' "$tmp/actions")" = 'start 226' ] || fail "late RUN was not accepted once"
    else
        grep -q '^start ' "$tmp/actions" && fail "started iAP without RUN"
    fi
    [ ! -e "$BRIDGE" ] && [ "$(cat "$GADGET/UDC")" = controller ] || fail "guest stop stranded the port"
    [ "$(grep -v '^start ' "$tmp/actions")" = "$(printf 'linux-pause\nlinux-resume\nrelease guest')" ] ||
        fail "wrong ownership transitions: $(cat "$tmp/actions")"
done

echo "test-usbd-guest: ok"
