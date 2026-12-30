#!/bin/sh
# Checks the Quick Menu's USB-connection and accessory work where no player is
# needed: the podium-radio-ctl verbs against a temporary state tree, and the
# menu page driven with scripted keys against a stand-in ctl.
#
# What it proves: the state files are written where the runtime reads them, an
# accessory the foreground guest cannot drive is refused instead of stored, and
# the menu both refuses that choice and sends a supported one to the ctl.
#
# Usage: sh firmware/poc/tests/test-present.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

ctlsh="$poc/podium-radio-ctl"
mkdir -p "$tmp/config" "$tmp/ui1" "$tmp/ui2" "$tmp/fm" "$tmp/bin"
printf '0\n' > "$tmp/fm/power"
: > "$tmp/fm/frequency"
# The kernel's tuner capture, without ALSA: only the device names are needed.
# Marker files $tmp/mic and $tmp/bt add an internal microphone capture line
# and a BlueALSA SCO capture PCM so the preference and fallback paths can be
# checked without sound hardware.
cat > "$tmp/bin/arecord" <<EOF
#!/bin/sh
case "\$1" in
-l)
    echo "card 0: MT [MT], device 2: FM Capture [FM Capture]"
    [ -f "$tmp/mic" ] && echo "card 1: Y2Audio [Y2Audio], device 1: Microphone [Y2 Capture]"
    exit 0;;
-L)
    [ -f "$tmp/bt" ] && echo "bluealsa:DEV=AA:BB:CC:DD:EE:FF,PROFILE=sco"
    echo default
    exit 0;;
*) exit 1;;
esac
EOF
chmod 755 "$tmp/bin/arecord"

# --- the action layer -------------------------------------------------------
sh -n "$ctlsh" || fail "podium-radio-ctl has a syntax error"

# A guest that speaks only mass storage: every accessory role must be refused.
run_ctl() {          # run_ctl MODE VERB [ARG...]
    mode=$1; shift
    PODIUM_MODE="$mode" PODIUM_CONFIG_DIR="$tmp/config" \
    PODIUM_PRESENT_FILE="$tmp/usb-present" PODIUM_ACCESSORY_DIR="$tmp/acc" \
    PODIUM_MIC_CAPTURE="${PODIUM_MIC_CAPTURE-alsa:test-mic}" \
    PODIUM_FM_CAPTURE="${PODIUM_FM_CAPTURE-}" \
    PODIUM_FM_SYSFS="$tmp/fm" \
    PODIUM_FM_MODE_FILE="$tmp/fm-mode" PODIUM_FM_FREQ_FILE="$tmp/fm-freq" \
    PODIUM_FM_STATIONS_FILE="$tmp/fm-stations" PODIUM_FM_REQUEST="$tmp/fm-request" \
    PODIUM_FM_LOCATION_FILE="$tmp/fm-location" PODIUM_FM_ONLINE_OFFLINE=1 \
    PODIUM_POWER_QUICK_MENU_FILE="$tmp/power-quick-menu" \
    PODIUM_REBORN_GUI_MODE_FILE="$tmp/reborn-gui-mode" \
    PODIUM_MIC_WATCH_DISABLE=1 PODIUM_MIC_WATCH_PID="$tmp/mic-watch.pid" \
    PATH="$tmp/bin:$PATH" \
        "$ctlsh" "$@"
}
run_ctl_nomem() {    # no PODIUM_MIC_CAPTURE: the board sources decide
    (PODIUM_MIC_CAPTURE=; export PODIUM_MIC_CAPTURE; run_ctl "$@")
}

run_ctl rockbox present > "$tmp/present.txt" || fail "present failed"
grep -qx "computer	rockbox" "$tmp/present.txt" ||
    fail "present does not report the default connection and the guest"

if run_ctl rockbox present-set dock > "$tmp/dock.txt" 2>&1; then
    fail "Rockbox was allowed an iAP dock"
fi
grep -q "^error	.*iAP" "$tmp/dock.txt" || fail "the refusal does not name iAP"
[ -e "$tmp/usb-present" ] && fail "a refused choice was stored anyway"

if run_ctl "rockbox:podbox" present-set audio > "$tmp/audio.txt" 2>&1; then
    fail "a Rockbox fork was allowed a USB-audio role"
fi
grep -q "^error	.*audio" "$tmp/audio.txt" || fail "the audio refusal is unclear"

# The adapted serial cable is an iAP role too: a mass-storage-only guest has no
# use for it, and a stored choice would arm a port nothing drives.
if run_ctl rockbox present-set serial > "$tmp/serial.txt" 2>&1; then
    fail "Rockbox was allowed the iAP serial cable"
fi
grep -q "^error	.*iAP serial" "$tmp/serial.txt" || fail "the serial refusal is unclear"

# The iPod software drives both accessory roles.
run_ctl ipod present-set dock > /dev/null || fail "the iPod software was refused an iAP dock"
[ "$(cat "$tmp/usb-present")" = dock ] || fail "the dock choice was not stored"
run_ctl ipod present > "$tmp/present2.txt" || fail "present failed after the change"
grep -qx "dock	ipod" "$tmp/present2.txt" || fail "present does not report the stored choice"
run_ctl ipod present-set serial > /dev/null || fail "the iPod software was refused the iAP cable"
[ "$(cat "$tmp/usb-present")" = serial ] || fail "the serial choice was not stored"
run_ctl ipod present > "$tmp/present3.txt" || fail "present failed after the cable choice"
grep -qx "serial	ipod" "$tmp/present3.txt" || fail "present does not report the cable"

# Plain connections work for every guest.
run_ctl rockbox present-set charge > /dev/null || fail "a Rockbox guest was refused a charger"
[ "$(cat "$tmp/usb-present")" = charge ] || fail "the charger choice was not stored"

# Accessories, including the frequency line the runtime reads.
run_ctl rockbox acc-mic on > /dev/null || fail "acc-mic on failed"
[ "$(cat "$tmp/acc/mic")" = on ] || fail "the microphone state was not stored"
mkdir -p "$tmp/fm"
printf '1\n' > "$tmp/fm/power"
printf '91700\n' > "$tmp/fm/frequency"
# Rockbox has no FM radio path: attaching it must be refused, while turning
# an already-attached remote off stays allowed.
if run_ctl rockbox acc-fm on > "$tmp/rb-fm.txt" 2>&1; then
    fail "Rockbox was allowed the FM radio accessory"
fi
grep -q "^error	.*FM" "$tmp/rb-fm.txt" || fail "the Rockbox FM refusal is unclear"
run_ctl rockbox acc-fm off > /dev/null || fail "Rockbox could not clear an old FM choice"
# The iPod software can attach and withdraw the radio remote.
run_ctl ipod acc-fm on > /dev/null || fail "acc-fm on failed for the iPod software"
[ "$(cat "$tmp/fm/power")" = 1 ] || fail "the menu powered the tuner itself"
[ "$(cat "$tmp/fm/frequency")" = 91700 ] || fail "the menu tuned the tuner itself"
[ "$(cat "$tmp/acc/fm-device")" = alsa:plughw:0,2 ] || fail "the tuner capture was not recorded"
[ "$(sed -n 1p "$tmp/acc/fm")" = on ] || fail "the FM switch was not stored"
# The guest's Radio Remote writes the station it tunes. Toggling the menu
# switch must preserve that frequency line and never touch the tuner itself.
printf 'on\n101700\n' > "$tmp/acc/fm"
run_ctl ipod acc-state > "$tmp/acc.txt" || fail "acc-state failed"
grep -qx "mic	on" "$tmp/acc.txt" || fail "acc-state misses the microphone"
grep -qx "fm	on" "$tmp/acc.txt" || fail "acc-state misses the FM radio"
grep -qx "freq	101700" "$tmp/acc.txt" || fail "acc-state misses the frequency"
grep -qx "mic_available	1" "$tmp/acc.txt" || fail "acc-state misses the microphone device"
grep -qx "fm_available	1" "$tmp/acc.txt" || fail "acc-state misses the FM device"
run_ctl ipod acc-fm off > /dev/null || fail "acc-fm off failed"
[ "$(cat "$tmp/fm/power")" = 1 ] || fail "the menu powered the tuner off itself"
[ "$(sed -n 1p "$tmp/acc/fm")" = off ] || fail "the FM switch was not cleared"
[ "$(sed -n 2p "$tmp/acc/fm")" = 101700 ] || fail "switching the radio dropped the station"
run_ctl ipod acc-fm on > /dev/null || fail "acc-fm on again failed"
[ "$(cat "$tmp/fm/frequency")" = 91700 ] || fail "the menu retuned on attach"
[ "$(sed -n 2p "$tmp/acc/fm")" = 101700 ] || fail "reattaching dropped the station"
run_ctl ipod acc-fm on 12 > /dev/null 2>&1 && fail "acc-fm still accepted a frequency"
run_ctl rockbox mic-source bogus >/dev/null 2>&1 && fail "mic-source accepted an unknown source"
pass "ctl state and capability gating"

# FM broker modes: canonical off/on/alt, the old native/iridium values, the
# Radio Remote follow the mode, and fm-open is gated on alt + jack + tuner.
# The iPod software defaults to On whenever a plug is in the 3.5mm jack; the
# first fm-state keeps the emulated Radio Remote withdrawn (the Y2 Radio
# extension opens Apple's Radio screen through its tuner hooks), and On never
# attaches the remote.
rm -f "$tmp/fm-mode" "$tmp/acc/fm"
run_ctl ipod fm-mode > "$tmp/fm-mode.txt" || fail "fm-mode read failed"
grep -qx "on" "$tmp/fm-mode.txt" || fail "iPod default FM mode is not On"
run_ctl rockbox fm-mode > "$tmp/fm-mode-rb.txt" || fail "fm-mode read failed for Rockbox"
grep -qx "alt" "$tmp/fm-mode-rb.txt" || fail "Rockbox default FM mode is not Alt"
run_ctl ipod fm-mode > /dev/null || fail "fm-mode read failed after default On"
PODIUM_DOCK_JACK=1 run_ctl ipod fm-state > "$tmp/fm-state-default.txt" || fail "fm-state failed at default On"
grep -qx "mode	on" "$tmp/fm-state-default.txt" || fail "fm-state did not report default On"
[ "$(sed -n 1p "$tmp/acc/fm")" = on ] || fail "default On did not attach the Radio Remote"
PODIUM_DOCK_JACK=0 run_ctl ipod fm-state > "$tmp/fm-state-nojack.txt" || fail "fm-state failed with the plug pulled"
[ "$(sed -n 1p "$tmp/acc/fm")" = off ] || fail "pulling the jack did not withdraw the Radio Remote"
[ "$(sed -n 2p "$tmp/acc/fm")" = 98500 ] || fail "default On lost the frequency line"
rm -f "$tmp/acc/fm" "$tmp/fm-request"
PODIUM_DOCK_JACK=1 run_ctl ipod fm-mode on > "$tmp/fm-on.txt" || fail "fm-mode on failed"
grep -qx "mode	on" "$tmp/fm-on.txt" || fail "fm-mode on did not report On"
[ "$(sed -n 1p "$tmp/acc/fm")" = on ] || fail "On did not attach the Radio Remote"
[ "$(sed -n 2p "$tmp/acc/fm")" = 98500 ] || fail "On lost the default frequency line"
PODIUM_DOCK_JACK=1 run_ctl ipod fm-state > "$tmp/fm-state-on.txt" || fail "fm-state failed"
grep -qx "mode	on" "$tmp/fm-state-on.txt" || fail "fm-state did not report canonical On"
if run_ctl rockbox fm-mode on > "$tmp/rb-fm-mode.txt" 2>&1; then
    fail "Rockbox was allowed the native FM accessory mode"
fi
grep -q "^error" "$tmp/rb-fm-mode.txt" || fail "the Rockbox On refusal is unclear"
if PODIUM_DOCK_JACK=1 run_ctl ipod fm-open > "$tmp/fm-open-on.txt" 2>&1; then
    fail "fm-open succeeded while the mode was On"
fi
grep -q "^error" "$tmp/fm-open-on.txt" || fail "the non-Alt fm-open refusal is unclear"
PODIUM_DOCK_JACK=1 run_ctl ipod fm-mode alt > "$tmp/fm-alt.txt" || fail "fm-mode alt failed"
grep -qx "mode	alt" "$tmp/fm-alt.txt" || fail "fm-mode alt did not report Alt"
[ "$(sed -n 1p "$tmp/acc/fm")" = off ] || fail "Alt did not withdraw the Radio Remote"
if PODIUM_DOCK_JACK=0 run_ctl ipod fm-open > "$tmp/fm-open-nojack.txt" 2>&1; then
    fail "fm-open succeeded without headphones"
fi
grep -q "^error" "$tmp/fm-open-nojack.txt" || fail "the no-jack fm-open refusal is unclear"
PODIUM_DOCK_JACK=1 run_ctl ipod fm-open > "$tmp/fm-open.txt" || fail "fm-open failed in Alt with headphones"
grep -qx "ok" "$tmp/fm-open.txt" || fail "fm-open did not answer ok"
[ -e "$tmp/fm-request" ] || fail "fm-open did not create the FM request"
# Old values native/iridium still map cleanly; bogus rejected.
printf 'native\n' > "$tmp/fm-mode"
run_ctl ipod fm-state > "$tmp/fm-old-on.txt" || fail "fm-state failed on old native value"
grep -qx "mode	on" "$tmp/fm-old-on.txt" || fail "old native value did not read as On"
printf 'iridium\n' > "$tmp/fm-mode"
run_ctl ipod fm-state > "$tmp/fm-old-alt.txt" || fail "fm-state failed on old iridium value"
grep -qx "mode	alt" "$tmp/fm-old-alt.txt" || fail "old iridium value did not read as Alt"
run_ctl ipod fm-mode bogus >/dev/null 2>&1 && fail "fm-mode accepted an unknown mode"
pass "FM broker modes, Radio Remote gating and fm-open validation"

# Online station info location & Hold Power for Quick Menu toggle.
run_ctl ipod fm-location > "$tmp/fm-loc-def.txt" || fail "fm-location default read failed"
grep -qx "auto" "$tmp/fm-loc-def.txt" || fail "fm-location did not default to auto"
run_ctl ipod fm-location "London, GB" > "$tmp/fm-loc-set.txt" || fail "fm-location set failed"
grep -qx "location	London, GB" "$tmp/fm-loc-set.txt" || fail "fm-location did not store custom location"
run_ctl ipod fm-location off > /dev/null || fail "fm-location off failed"
[ "$(run_ctl ipod fm-location)" = off ] || fail "fm-location did not read off"
if run_ctl ipod fm-location-search London > "$tmp/fm-lsearch.txt" 2>&1; then
    fail "fm-location-search worked without a network"
fi
grep -q "No internet connection" "$tmp/fm-lsearch.txt" ||
    fail "fm-location-search offline error mismatch: $(cat "$tmp/fm-lsearch.txt")"
run_ctl ipod power-quick-menu > "$tmp/pqm-def.txt" || fail "power-quick-menu default read failed"
grep -qx "on" "$tmp/pqm-def.txt" || fail "power-quick-menu did not default to on"
run_ctl ipod power-quick-menu off > /dev/null || fail "power-quick-menu off failed"
[ "$(run_ctl ipod power-quick-menu)" = off ] || fail "power-quick-menu did not read off"
run_ctl ipod power-quick-menu on > /dev/null || fail "power-quick-menu on failed"
run_ctl ipod power-quick-menu bogus >/dev/null 2>&1 && fail "power-quick-menu accepted invalid value"
pass "fm-location and power-quick-menu settings"
[ "$(run_ctl ipod reborn-gui)" = off ] || fail "reborn-gui did not default to off"
run_ctl ipod reborn-gui on > /dev/null || fail "reborn-gui on failed"
[ "$(run_ctl ipod reborn-gui)" = on ] || fail "reborn-gui did not read on"
run_ctl ipod reborn-gui off > /dev/null || fail "reborn-gui off failed"
run_ctl ipod reborn-gui bogus >/dev/null 2>&1 && fail "reborn-gui accepted invalid value"
pass "reborn-gui setting"

# The microphone accessory is always presentable: without any capture source it
# still turns on (acc.c feeds silence) so the guest keeps Voice Memos. Device
# selection follows the preference and falls back to the other source.
rm -f "$tmp/mic" "$tmp/bt" "$tmp/acc/mic.pcm" "$tmp/acc/mic-device"
run_ctl_nomem rockbox acc-mic on > /dev/null || fail "acc-mic on refused without a capture source"
[ "$(cat "$tmp/acc/mic")" = on ] || fail "the microphone state was not stored without a source"
[ -e "$tmp/acc/mic-device" ] && fail "a capture device was named with no source present"
: > "$tmp/mic"
run_ctl_nomem rockbox mic-refresh > /dev/null || fail "mic-refresh failed"
[ "$(cat "$tmp/acc/mic-device")" = alsa:plughw:1,1 ] || fail "the internal capture device was not selected"
: > "$tmp/bt"
run_ctl_nomem rockbox mic-source bluetooth > /dev/null || fail "mic-source bluetooth failed"
[ "$(cat "$tmp/acc/mic-source")" = bluetooth ] || fail "the Bluetooth preference was not stored"
[ "$(cat "$tmp/acc/mic-device")" = "bluealsa:DEV=AA:BB:CC:DD:EE:FF,PROFILE=sco" ] ||
    fail "the Bluetooth microphone was not preferred when available"
run_ctl rockbox acc-state > "$tmp/acc-bt.txt" || fail "acc-state failed"
grep -qx "mic_source	bluetooth" "$tmp/acc-bt.txt" || fail "acc-state misses the microphone source"
rm -f "$tmp/bt"
run_ctl_nomem rockbox mic-refresh > /dev/null || fail "mic-refresh fallback failed"
[ "$(cat "$tmp/acc/mic-device")" = alsa:plughw:1,1 ] ||
    fail "Bluetooth preference did not fall back to the internal microphone"
rm -f "$tmp/mic"
: > "$tmp/bt"
run_ctl_nomem rockbox mic-source internal > /dev/null || fail "mic-source internal failed"
[ "$(cat "$tmp/acc/mic-source")" = internal ] || fail "the internal preference was not stored"
[ "$(cat "$tmp/acc/mic-device")" = "bluealsa:DEV=AA:BB:CC:DD:EE:FF,PROFILE=sco" ] ||
    fail "Internal preference did not fall back to the Bluetooth microphone"
rm -f "$tmp/mic" "$tmp/bt"
run_ctl_nomem rockbox mic-refresh > /dev/null || fail "mic-refresh with no source failed"
[ -e "$tmp/acc/mic-device" ] && fail "a stale capture device remained with no source"
[ "$(cat "$tmp/acc/mic")" = on ] || fail "mic-refresh withdrew the microphone accessory"
pass "microphone source preference and fallbacks"

# --- the menu page ----------------------------------------------------------
cc -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" \
    -o "$tmp/podium-radio" "$poc/podium-radio.c" -lm -lpthread ||
    fail "podium-radio does not build on the host"

# A stand-in for the ctl script: it records every verb the menu asks for and
# answers in the same format, so no radio or panel hardware is needed.
cat > "$tmp/ctl" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$PODIUM_TEST_LOG"
case "$1" in
present)   printf 'computer\t%s\n' "${PODIUM_TEST_GUEST:-rockbox}" ;;
acc-state) printf 'mic\toff\nfm\t%s\nfreq\t98500\nmic_source\t%s\n' "${PODIUM_TEST_FM:-off}" "${PODIUM_TEST_MIC_SOURCE:-internal}" ;;
fm-state)
    mode=${PODIUM_TEST_FM_MODE:-}
    if [ -z "$mode" ]; then
        case "${PODIUM_TEST_GUEST:-rockbox}" in rockbox*) mode=alt;; *) mode=on;; esac
    fi
    jack=${PODIUM_TEST_JACK:-}
    if [ -z "$jack" ]; then
        case "${PODIUM_TEST_GUEST:-rockbox}" in rockbox*) jack=0;; *) jack=1;; esac
    fi
    printf 'available\t%s\njack\t%s\nmode\t%s\npowered\t%s\nkhz\t96500\nsignal\t-48\nstereo\t0\ncapture\tplughw:0,2\n' "${PODIUM_TEST_AVAILABLE:-1}" "$jack" "$mode" "${PODIUM_TEST_POWERED:-0}" ;;
fm-jack)
    jack=${PODIUM_TEST_JACK:-}
    if [ -z "$jack" ]; then
        case "${PODIUM_TEST_GUEST:-rockbox}" in rockbox*) jack=0;; *) jack=1;; esac
    fi
    printf '%s\n' "$jack" ;;
fm-mode)
    mode=${PODIUM_TEST_FM_MODE:-}
    if [ -z "$mode" ]; then
        case "${PODIUM_TEST_GUEST:-rockbox}" in rockbox*) mode=alt;; *) mode=on;; esac
    fi
    printf '%s\n' "${2:-$mode}" ;;
fm-location)
    f="$PODIUM_TEST_LOG.fm-location"
    if [ $# -ge 2 ]; then shift; printf '%s\n' "$*" > "$f"; echo ok
    elif [ -f "$f" ]; then cat "$f"
    else echo auto; fi ;;
fm-location-search)
    f="$PODIUM_TEST_LOG.fm-location-search"
    if [ -f "$f" ]; then cat "$f"
    else
        printf 'London, England\tUnited Kingdom\tLondon, England, GB\n'
        printf 'London, Ontario\tCanada\tLondon, Ontario, CA\n'
    fi ;;
fm-rds-lookup) echo ok ;;
fm-stations|fm-scan) printf '95100\t-30\n102400\t-31\n' ;;
fm-tune)   printf 'khz\t%s\nok\n' "${2:-0}" ;;
fm-seek)   printf 'khz\t102400\nok\n' ;;
fm-power|fm-open) echo ok ;;
route)     printf 'speaker\n' ;;
usb-state) printf 'ok\tcomputer\t%s\tipod\t0\n' "${PODIUM_TEST_USB:-guest}" ;;
upscale|enhance|video-alt|power-quick-menu|reborn-gui)
    f="$PODIUM_TEST_LOG.$1"
    if [ $# -ge 2 ]; then printf '%s\n' "$2" > "$f"; echo ok
    elif [ -f "$f" ]; then cat "$f"
    elif [ "$1" = video-alt ] || [ "$1" = power-quick-menu ]; then echo on
    else echo off; fi ;;
guest-restart|guest-stop|system-poweroff)
    [ -n "${PODIUM_TEST_SLOW:-}" ] && sleep 0.4
    printf 'done\n' >> "$PODIUM_TEST_LOG.done"
    echo ok ;;
*)         echo ok ;;
esac
EOF
chmod 755 "$tmp/ctl"

menu() {             # menu KEYS LOGFILE UIDIR GUEST [FM] [JACK] [FMMODE]
    PODIUM_RADIO_TEST="$3" PODIUM_RADIO_CTL="$tmp/ctl" PODIUM_TEST_LOG="$2" \
    PODIUM_TEST_GUEST="$4" PODIUM_TEST_FM="${5:-off}" \
    PODIUM_TEST_JACK="${6:-}" PODIUM_TEST_FM_MODE="${7:-}" \
    PODIUM_RADIO_KEYS="$1" \
        "$tmp/podium-radio" ||
        fail "podium-radio exited non-zero for keys $1"
}

page() {             # page PAGE KEYS LOGFILE UIDIR GUEST [USB] [FMMODE]
    PODIUM_RADIO_TEST="$4" PODIUM_RADIO_CTL="$tmp/ctl" PODIUM_TEST_LOG="$3" \
    PODIUM_TEST_GUEST="$5" PODIUM_TEST_USB="${6:-guest}" \
    PODIUM_TEST_FM_MODE="${7:-}" \
    PODIUM_RADIO_KEYS="$2" \
        "$tmp/podium-radio" "$1" ||
        fail "podium-radio $1 exited non-zero for keys $2"
}

# Top page: FM Radio is row 0, USB row 1, Restart iPod, Shut Down iPod and Power Off Y2
# rows 7 to 9, Advanced the last, row 10. The USB page holds
# only Connect now and Mode; the roles page (Connection type) is a developer's
# page: Advanced > Development (row 0) > USB details (row 1) > Connection type.
# Down twice there reaches the iAP dock row. The guest is Rockbox, so the page
# must explain and store nothing.
: > "$tmp/log1"
menu "dddddddddddssdssddsbb" "$tmp/log1" "$tmp/ui1" rockbox
grep -qx "present" "$tmp/log1" || fail "the page never asked for the connection"
grep -qx "acc-state" "$tmp/log1" || fail "the page never asked for the accessory state"
grep -q "^present-set" "$tmp/log1" && fail "the menu stored a choice for Rockbox"
[ -s "$tmp/ui1/001.ppm" ] || fail "the page drew nothing"
pass "menu refuses an unsupported accessory"

# One Down reaches Charger, which Rockbox can use: the ctl must be called.
: > "$tmp/log2"
menu "dddddddddddssdssdsbb" "$tmp/log2" "$tmp/ui2" rockbox
grep -qx "present-set charge" "$tmp/log2" || fail "the charger choice never reached the ctl"
pass "menu sends a supported connection to the ctl"

# The same two Downs on the iPod software reach the dock row and select it, so
# the refusal above is the guest check and not a row the keys never reached.
mkdir -p "$tmp/ui3"
: > "$tmp/log3"
menu "dddddddddddssdssddsbb" "$tmp/log3" "$tmp/ui3" ipod
grep -qx "present-set dock" "$tmp/log3" || fail "the dock row is unreachable for the iPod software"
pass "menu offers the dock to the iPod software"

# The adapted-cable row: Advanced > Development > USB details >
# Connection type > iAP cable. Rockbox is refused there, the iPod software can
# choose it.
mkdir -p "$tmp/ui4" "$tmp/ui5"
: > "$tmp/log4"
menu "dddddddddddssdssdddsbb" "$tmp/log4" "$tmp/ui4" rockbox
grep -q "^present-set" "$tmp/log4" && fail "the menu stored the iAP cable for Rockbox"
: > "$tmp/log5"
menu "dddddddddddssdssdddsbb" "$tmp/log5" "$tmp/ui5" ipod
grep -qx "present-set serial" "$tmp/log5" || fail "the cable row is unreachable for the iPod software"
pass "menu offers the iAP cable to the iPod software only"

# The connection: Quick Menu > USB > Connect now runs the ctl verb that
# presents the player to the computer on the cable. There is exactly one such row,
# so a second path cannot drift.
: > "$tmp/log8"
mkdir -p "$tmp/ui8"
menu "dssb" "$tmp/log8" "$tmp/ui8" ipod
grep -qx "usb-connect-now" "$tmp/log8" || fail "the Connect now row never reached the ctl"
pass "menu connects the player to a computer in one press"

# Mode: the USB page's second row switches Default (the guest's own USB) to
# Alternative (Iridium presents the same iPod) in one press.
: > "$tmp/log13"
mkdir -p "$tmp/ui13"
menu "dsdsb" "$tmp/log13" "$tmp/ui13" ipod
grep -qx "usb-prefer linux" "$tmp/log13" || fail "the Mode row never switched to Alternative"
# The switch can be stopped with Menu, so its busy page must still say so.
switch_line=$(grep -F "Switching" "$tmp/ui13/busy.txt" 2>/dev/null | tail -1)
case "$switch_line" in *"Press {BACK} to cancel."*) ;; *)
    fail "a cancellable action lost its cancel hint" ;;
esac
pass "menu switches the USB mode in one press and a cancellable switch still offers Menu"

# The top-page FM Radio row opens the three-way Off / On / Alt page. Off and
# On call fm-mode (the host attaches or withdraws the remote), and the row is
# hidden for Rockbox when no headphones are plugged in.
mkdir -p "$tmp/ui6" "$tmp/ui7" "$tmp/ui6r" "$tmp/ui7r"
: > "$tmp/log6"
menu "sds" "$tmp/log6" "$tmp/ui6" ipod off 1 off
grep -qx "fm-mode on" "$tmp/log6" || fail "the mode page did not turn On from Off"
: > "$tmp/log6b"
menu "sus" "$tmp/log6b" "$tmp/ui6" ipod on 1 on
grep -qx "fm-mode off" "$tmp/log6b" || fail "the mode page could not turn the radio Off"
grep -q "^acc-fm" "$tmp/log6" && fail "the mode page still used acc-fm instead of fm-mode"
: > "$tmp/log6r"
menu "sb" "$tmp/log6r" "$tmp/ui6r" rockbox on
grep -q "^fm-mode\|^acc-fm" "$tmp/log6r" && fail "Rockbox was still offered the FM radio row without headphones"
: > "$tmp/log7"
menu "dddddddddddssdssddsb" "$tmp/log7" "$tmp/ui7" ipod on
grep -qx "present" "$tmp/log7" || fail "the connection page moved when the radio row changed"
pass "FM radio Off/On modes are chosen on the three-way page and hidden without headphones"

# With headphones in, Rockbox gets the FM Radio row in Alt mode. Selecting Alt
# asks Back / Continue, then hands the front end the request for the Iridium FM
# player, which asks --fm-confirm, stops the guest and starts --fm.
mkdir -p "$tmp/ui6i"
: > "$tmp/log6i"
menu "sss" "$tmp/log6i" "$tmp/ui6i" rockbox off 1 alt
grep -qx "fm-mode alt" "$tmp/log6i" || fail "Alt mode was not stored before opening the FM player"
grep -qx "fm-open" "$tmp/log6i" || fail "the FM radio row did not ask for the FM player"
grep -q "^acc-fm" "$tmp/log6i" && fail "Alt FM mode attached the radio remote"
pass "FM radio in Alt mode asks the front end for the FM player"

# The Alt question takes Continue (right pill) and Back cancels without
# leaving the menu or asking for the player.
mkdir -p "$tmp/ui6a"
: > "$tmp/log6a"
menu "sddss" "$tmp/log6a" "$tmp/ui6a" ipod off 1 off
grep -qx "fm-mode alt" "$tmp/log6a" || fail "Alt Continue did not store Alt mode"
grep -qx "fm-open" "$tmp/log6a" || fail "Alt Continue did not open the FM player"
: > "$tmp/log6x"
menu "sddsb" "$tmp/log6x" "$tmp/ui6a" ipod off 1 off
grep -q "^fm-open" "$tmp/log6x" && fail "Alt Back still opened the FM player"
pass "the Alt mode question offers Continue and Back"

# Already in Alt mode: choosing Alt again does not ask the switch question.
# The trailing Back key would cancel the question if one appeared, so a log
# with fm-mode alt and fm-open proves the prompt was skipped.
mkdir -p "$tmp/ui6s"
: > "$tmp/log6s"
menu "ssb" "$tmp/log6s" "$tmp/ui6s" ipod off 1 alt
grep -qx "fm-mode alt" "$tmp/log6s" || fail "Alt again did not store Alt mode"
grep -qx "fm-open" "$tmp/log6s" || fail "Alt again did not open the FM player"
pass "choosing Alt again in the Quick Menu skips the switch question"

# No plug in the 3.5 mm jack means no antenna: the row is not offered at all.
mkdir -p "$tmp/ui6h"
: > "$tmp/log6h"
menu "ss" "$tmp/log6h" "$tmp/ui6h" ipod off 0
grep -qx "usb-connect-now" "$tmp/log6h" || fail "without headphones the first row was not USB"
grep -q "^acc-fm" "$tmp/log6h" && fail "the FM radio row was offered without headphones"
pass "FM radio is hidden when no headphones are plugged in"

# Settings > Guest Modes: one page for the FM, USB and Video Playback guest
# modes. Each row shows the current mode and changes it through the same ctl
# verbs as the Quick Menu (fm-mode) and the USB and Advanced pages
# (usb-prefer, video-alt).
mkdir -p "$tmp/uiGM1" "$tmp/uiGM2" "$tmp/uiGM3"
: > "$tmp/logGM1"
page guest-modes "sdsb" "$tmp/logGM1" "$tmp/uiGM1" ipod guest off
grep -qx "fm-mode on" "$tmp/logGM1" || fail "Guest Modes FM Radio row did not set On"
[ -s "$tmp/uiGM1/001.ppm" ] || fail "the Guest Modes page drew nothing"
: > "$tmp/logGM2"
page guest-modes "dsdsbb" "$tmp/logGM2" "$tmp/uiGM2" ipod guest
grep -qx "usb-prefer linux" "$tmp/logGM2" || fail "Guest Modes USB row did not switch mode"
: > "$tmp/logGM3"
page guest-modes "ddsb" "$tmp/logGM3" "$tmp/uiGM3" ipod guest
grep -qx "video-alt off" "$tmp/logGM3" || fail "Guest Modes Video Playback row did not switch"
pass "Guest Modes changes FM, USB and Video Playback through the shared settings"

# Online Station Info > Set Location: the search screen (magnifier keyboard),
# the matching places list with "Search Again", then the pick is stored with
# fm-location. Typing "am": Select on 'a', wheel twelve times to 'm', Select,
# then sixteen times to Done, Select. Result row 0 is London, England, GB.
mkdir -p "$tmp/uiFL1" "$tmp/uiFL2"
: > "$tmp/logFL1"
type_am="s$(printf 'dddddddddddd')s$(printf 'dddddddddddddddd')s"
menu "sdddsds${type_am}s" "$tmp/logFL1" "$tmp/uiFL1" ipod off 1 off
grep -qx "fm-location-search am" "$tmp/logFL1" ||
    fail "the location search did not send the typed place name"
[ "$(cat "$tmp/logFL1.fm-location" 2>/dev/null)" = "London, England, GB" ] ||
    fail "picking the first place did not save it: $(cat "$tmp/logFL1.fm-location" 2>/dev/null)"
[ -s "$tmp/uiFL1/001.ppm" ] || fail "the location search drew nothing"
# One Down picks the second place, so the list is a real picker.
: > "$tmp/logFL2"
menu "sdddsds${type_am}ds" "$tmp/logFL2" "$tmp/uiFL2" ipod off 1 off
[ "$(cat "$tmp/logFL2.fm-location" 2>/dev/null)" = "London, Ontario, CA" ] ||
    fail "picking the second place did not save it: $(cat "$tmp/logFL2.fm-location" 2>/dev/null)"
pass "Set Location searches for a place and saves the one picked from the list"

# "Search Again" reopens the keyboard with the query kept; Done searches the
# same name again, so the ctl is asked twice and a pick still saves.
: > "$tmp/logFL3"
type_done="$(printf 'd%.0s' $(seq 1 28))s"
menu "sdddsds${type_am}dds${type_done}s" "$tmp/logFL3" "$tmp/uiFL1" ipod off 1 off
[ "$(grep -c '^fm-location-search am$' "$tmp/logFL3")" -eq 2 ] ||
    fail "Search Again did not run the search a second time: $(grep -c '^fm-location-search am$' "$tmp/logFL3")"
[ "$(cat "$tmp/logFL3.fm-location" 2>/dev/null)" = "London, England, GB" ] ||
    fail "picking a place after Search Again did not save it"

# No matches: the notice is shown and the page returns to the keyboard; Back
# leaves the picker without storing anything.
: > "$tmp/logFL4"
: > "$tmp/logFL4.fm-location-search"
menu "sdddsds${type_am}sb" "$tmp/logFL4" "$tmp/uiFL1" ipod off 1 off
grep -qx "fm-location-search am" "$tmp/logFL4" || fail "the empty search never reached the ctl"
[ ! -e "$tmp/logFL4.fm-location" ] || fail "an empty search saved a location anyway"
pass "Search Again repeats the query and an empty result saves nothing"

# The question itself: Continue exits 0, Back exits 1. When the tuner is
# already in Alt mode with the antenna jack in (the Y2 Radio extension calls
# fm-open in that state) there is no "Switch to Alt mode?" question: the
# player opens straight away, even with Back queued as the only key.
mkdir -p "$tmp/ui6c"
PODIUM_RADIO_TEST="$tmp/ui6c" PODIUM_RADIO_KEYS=s "$tmp/podium-radio" --fm-confirm ||
    fail "--fm-confirm did not accept Start Radio"
if PODIUM_RADIO_TEST="$tmp/ui6c" PODIUM_RADIO_KEYS=b "$tmp/podium-radio" --fm-confirm; then
    fail "--fm-confirm accepted Menu as yes"
fi
PODIUM_RADIO_TEST="$tmp/ui6c" PODIUM_RADIO_CTL="$tmp/ctl" \
PODIUM_TEST_LOG="$tmp/log6c" PODIUM_TEST_FM_MODE=alt PODIUM_TEST_JACK=1 \
PODIUM_RADIO_KEYS=b "$tmp/podium-radio" --fm-confirm ||
    fail "--fm-confirm asked again in Alt mode with the jack in"
if PODIUM_RADIO_TEST="$tmp/ui6c" PODIUM_RADIO_CTL="$tmp/ctl" \
   PODIUM_TEST_LOG="$tmp/log6c" PODIUM_TEST_FM_MODE=alt PODIUM_TEST_JACK=0 \
   PODIUM_RADIO_KEYS=b "$tmp/podium-radio" --fm-confirm; then
    fail "--fm-confirm skipped the question in Alt mode without the jack"
fi
if PODIUM_RADIO_TEST="$tmp/ui6c" PODIUM_RADIO_CTL="$tmp/ctl" \
   PODIUM_TEST_LOG="$tmp/log6c" PODIUM_TEST_FM_MODE=alt PODIUM_TEST_JACK=1 \
   PODIUM_TEST_AVAILABLE=0 PODIUM_RADIO_KEYS=b "$tmp/podium-radio" --fm-confirm; then
    fail "--fm-confirm skipped the question with no tuner available"
fi
pass "the FM radio question takes yes and no and is skipped only when Alt, jack and tuner are ready"

# The Iridium FM player: a redraw of Apple's OSOS 2.0.5 Radio screen. The
# stand-in ctl answers the tuner verbs, so the whole flow runs without sound
# hardware. Keys: d = wheel (volume in Default, +100 kHz in Tuning), s =
# Center (opens/closes the dial), p = Play/Pause (tuner standby and wake),
# R = hold Next (seek), w = timeout (a timed layout returns to Default),
# b + s = Menu then confirm stop.
mkdir -p "$tmp/ui6p"
: > "$tmp/log6p"
: > "$tmp/rds6p"
PODIUM_RADIO_TEST="$tmp/ui6p" PODIUM_RADIO_CTL="$tmp/ctl" PODIUM_TEST_LOG="$tmp/log6p" \
PODIUM_TEST_GUEST=ipod PODIUM_TEST_JACK=1 PODIUM_TEST_POWERED=1 PODIUM_TEST_FM_MODE=alt \
PODIUM_RDS_FILE="$tmp/rds6p" PODIUM_FM_VOLUME_FILE="$tmp/fm-volume6p" \
PODIUM_FM_PRESETS_FILE="$tmp/fm-presets6p" PODIUM_RADIO_KEYS="dwsdRppsbs" \
    "$tmp/podium-radio" --fm || fail "--fm exited non-zero"
grep -qx "fm-power on" "$tmp/log6p" || fail "the FM player did not power the tuner on"
grep -qx "fm-tune 96600" "$tmp/log6p" || fail "the wheel in the tuning layout did not tune up 100 kHz"
grep -qx "fm-power off" "$tmp/log6p" || fail "Play/Pause did not put the tuner in standby"
grep -qx "fm-seek up" "$tmp/log6p" || fail "holding Next did not seek"
[ "$(cat "$tmp/fm-volume6p" 2>/dev/null)" = 184 ] ||
    fail "the wheel in the listening layout did not change and save the volume"
set -- "$tmp/ui6p"/*.ppm
[ "$#" -ge 4 ] || fail "the FM player drew too few frames"
[ -s "$1" ] || fail "the FM player drew nothing"
cmp -s "$1" "$2" && fail "the wheel did not open the Volume layout"
cmp -s "$1" "$4" && fail "Center did not open the Classic tuning layout"
# With RDS the station name is the status-bar title and the RadioText fills
# the bottom strip; the frame must differ from the no-RDS frame.
mkdir -p "$tmp/ui6r"
: > "$tmp/log6r"
printf 'psn KQED\nrt KQED 88.5 FM\n' > "$tmp/rds6r"
PODIUM_RADIO_TEST="$tmp/ui6r" PODIUM_RADIO_CTL="$tmp/ctl" PODIUM_TEST_LOG="$tmp/log6r" \
PODIUM_TEST_GUEST=ipod PODIUM_TEST_JACK=1 PODIUM_TEST_POWERED=1 PODIUM_TEST_FM_MODE=alt \
PODIUM_RDS_FILE="$tmp/rds6r" PODIUM_FM_VOLUME_FILE="$tmp/fm-volume6r" \
PODIUM_FM_PRESETS_FILE="$tmp/fm-presets6r" PODIUM_RADIO_KEYS="bs" \
    "$tmp/podium-radio" --fm || fail "--fm exited non-zero with RDS"
set -- "$tmp/ui6r"/*.ppm
[ -s "$1" ] || fail "the FM player drew nothing with RDS"
cmp -s "$tmp/ui6p/001.ppm" "$1" && fail "RDS did not change the Radio screen"
pass "the FM player mirrors the OSOS Radio screen: volume, tuning, seek, standby and RDS"

# Restart iPod and Shut Down iPod are on the top page. Both ask first, then send
# their verb. Shutting down also closes the menu so the selector can own the
# panel; Back at the question sends nothing.
mkdir -p "$tmp/ui9" "$tmp/ui10"
: > "$tmp/log9"
menu "ddddddddss" "$tmp/log9" "$tmp/ui9" ipod
grep -qx "guest-restart" "$tmp/log9" || fail "Restart iPod never reached the ctl"
grep -q "^present-set" "$tmp/log9" && fail "Restart iPod changed the USB role"
pass "menu restarts the guest from its top page"
: > "$tmp/log10"
menu "dddddddddss" "$tmp/log10" "$tmp/ui10" ipod
grep -qx "guest-stop" "$tmp/log10" || fail "Stop guest never reached the ctl"
pass "menu stops the guest from its top page"
# Once confirmed, a power transition cannot be cancelled: the busy page gives
# no cancel instruction and Menu is ignored while the helper runs. A slow
# stand-in ctl plus PODIUM_RADIO_CANCEL asks for a cancel 150 ms into any
# cancellable helper call; the power verbs must still run to the end.
mkdir -p "$tmp/ui10b" "$tmp/ui10s" "$tmp/ui10p"
for spec in "ddddddddss:guest-restart:Restarting Your iPod:ui10b:log10b" \
            "dddddddddss:guest-stop:Shutting Down Your iPod:ui10s:log10s" \
            "ddddddddddssb:system-poweroff:Turning Off Your Y2:ui10p:log10p"; do
    keys=${spec%%:*}
    rest=${spec#*:}
    verb=${rest%%:*}
    rest=${rest#*:}
    heading=${rest%%:*}
    rest=${rest#*:}
    uidir=${rest%%:*}
    log=$tmp/${rest#*:}
    : > "$log"
    rm -f "$log.done"
    PODIUM_RADIO_CANCEL=1 PODIUM_TEST_SLOW=1 menu "$keys" "$log" "$tmp/$uidir" ipod
    grep -qx "$verb" "$log" || fail "$heading never reached the ctl"
    [ -s "$log.done" ] || fail "$heading was cancelled even though it cannot be cancelled"
    line=$(grep -F "$heading" "$tmp/$uidir/busy.txt" 2>/dev/null | tail -1)
    [ -n "$line" ] || fail "$heading page was not drawn"
    case "$line" in *cancel*) fail "$heading offered a cancel instruction" ;; esac
done
pass "restart, shut down and power off show no cancel hint and cannot be cancelled"

# Development is nested under Advanced: Quick Menu > Advanced > Development >
# Microphone source > Bluetooth calls the ctl. There is no duplicate SSH or
# microphone row on the Advanced page itself.
mkdir -p "$tmp/ui11"
: > "$tmp/log11"
menu "dddddddddddsssdsbbbb" "$tmp/log11" "$tmp/ui11" ipod
grep -qx "mic-source bluetooth" "$tmp/log11" ||
    fail "the microphone-source choice never reached the ctl"
pass "menu nests microphone source under Advanced > Development"

# Image settings default off when the ctl says "off" ("off" starts with the
# same letter as "on") and one Select toggles each row to on.
mkdir -p "$tmp/ui12"
: > "$tmp/log12"
menu "dddddddddddsddsusddsb" "$tmp/log12" "$tmp/ui12" ipod
grep -qx "enhance on" "$tmp/log12" || fail "Image enhancement did not toggle from off to on"
grep -qx "upscale on" "$tmp/log12" || fail "Upscaling did not toggle from off to on"
pass "menu toggles upscaling and image enhancement from off to on"

# Unlock row appears at the top of the Quick Menu when guest-hold is 1, and
# selecting it writes the unlock request file and exits the menu.
mkdir -p "$tmp/ui13"
: > "$tmp/log13"
printf '1\n' > "$tmp/guest-hold"
rm -f "$tmp/guest-unlock"
PODIUM_GUEST_HOLD_FILE="$tmp/guest-hold" PODIUM_GUEST_UNLOCK_FILE="$tmp/guest-unlock" \
    menu "s" "$tmp/log13" "$tmp/ui13" ipod
[ -f "$tmp/guest-unlock" ] || fail "Unlock row did not write guest-unlock when guest-hold is 1"
pass "Quick Menu shows Unlock at the top when locked and requests unlock"

echo "test-present: ok"
