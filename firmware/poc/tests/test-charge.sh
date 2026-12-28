#!/bin/sh
# Exercise podium-charge against fake BAT0 files.
#
# Checks the 70 mA step after a 10 mV fall at finish, restoring the old
# ceiling on hold and when finish clears, and the /run/podium/charged plug
# mark on cable removal and below 4.0 V.
set -eu

root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d)
pid=
cleanup() {
    [ -n "$pid" ] && kill "$pid" 2>/dev/null || :
    [ -n "$pid" ] && wait "$pid" 2>/dev/null || :
    rm -rf "$tmp"
}
trap cleanup EXIT INT TERM

echo 650000 > "$tmp/ceiling"

write_state() {
    # voltage_uV hold finish online present phase
    cat > "$tmp/state" <<EOF
phase=$6 source=1 source_valid=1 charge_limit_ua=650000
active=1 online=$4 present=$5 fault=0x0 sample_error=0 stop_error=0 paused=0 last_error=0
battery_uv=$1 baton_raw=0 isense_raw=0 pmic_die_mc=0 input_budget_ua=500000
chr_con0=0x0000 cv_status=0x0000 battery_ovp=0x0000 baton=0x0000 watchdog=0x0000 thermal=0x0000
watchdog_pets=0 last_pet_ms=0 total_seconds=0 cv_seconds=0 precharge_seconds=0 hold=$2 full=0 timeout=0
finish=$3 taper_samples=0 plateau_uv=0 topoff_done=0 full_rest_uv=0 recharge_uv=0
first_fault=0x0 at_ms=0 battery_uv=0 sample_error=0 chr=0x0 cv=0x0 ovp=0x0 watchdog=0x0 thermal=0x0
dormant_blocked=0 check_reg=0 check_mask=0 check_expected=0 check_actual=0 check_error=0
selector=0 stock_request_ua=0 class_ceiling_ua=0 thermal_level=0 thermal_cap_ua=0 owner_ceiling_ua=650000 vendor_max_ua=650000
sense_drop_uv=0 sense_offset_uv=0 sense_current_est_ua=0 sense_basis=bsp-200mohm-unvalidated
EOF
}

write_state 4175000 0 1 1 1 CONSTANT_VOLTAGE
printf '{"battery":{"percent":92,"status":"Charging","charging":true,"full_latched":false}}\n' > "$tmp/power.json"
PODIUM_CHARGING_STATE="$tmp/state" \
PODIUM_CHARGE_CEILING="$tmp/ceiling" \
PODIUM_CHARGED_FILE="$tmp/charged" \
PODIUM_FULL_ANCHOR="$tmp/anchor" \
PODIUM_POWER_JSON="$tmp/power.json" \
PODIUM_CHARGE_LOG="$tmp/charge.log" \
PODIUM_CHARGE_PID="$tmp/pid" \
PODIUM_CHARGE_INTERVAL=1 \
    /bin/sh "$root/firmware/poc/podium-charge" &
pid=$!

sleep 2
[ -f "$tmp/charged" ] || { echo "test-charge: finish did not set the plug mark" >&2; exit 1; }
[ "$(cat "$tmp/ceiling")" = 650000 ] || { echo "test-charge: ceiling changed too early" >&2; exit 1; }
# The gauge percent at finish (92 %) is saved as the full anchor.
[ "$(cat "$tmp/anchor" 2>/dev/null)" = 92 ] || { echo "test-charge: finish did not save the gauge anchor" >&2; exit 1; }

# 5 mV is not the 10 mV fall that ends the step.
write_state 4170000 0 1 1 1 CONSTANT_VOLTAGE
sleep 2
[ "$(cat "$tmp/ceiling")" = 650000 ] || { echo "test-charge: 5 mV fall took the 70 mA step" >&2; exit 1; }

write_state 4165000 0 1 1 1 CONSTANT_VOLTAGE
sleep 2
[ "$(cat "$tmp/ceiling")" = 70000 ] || { echo "test-charge: 10 mV fall did not take the 70 mA step" >&2; exit 1; }

# hold puts the old ceiling back and keeps the plug.
write_state 4165000 1 1 1 1 CONSTANT_VOLTAGE
sleep 2
[ "$(cat "$tmp/ceiling")" = 650000 ] || { echo "test-charge: hold did not restore the ceiling" >&2; exit 1; }
[ -f "$tmp/charged" ] || { echo "test-charge: hold removed the plug mark" >&2; exit 1; }

# finish clearing also restores; the plug stays on this cable above 4.0 V.
write_state 4150000 0 0 1 1 CONSTANT_VOLTAGE
sleep 2
[ "$(cat "$tmp/ceiling")" = 650000 ] || { echo "test-charge: finish 0 did not restore the ceiling" >&2; exit 1; }
[ -f "$tmp/charged" ] || { echo "test-charge: finish 0 removed the plug mark above 4.0 V" >&2; exit 1; }

# The cable goes: the plug mark is cleared, the full anchor stays.
write_state 4150000 0 0 0 0 NO_SOURCE
sleep 2
[ ! -f "$tmp/charged" ] || { echo "test-charge: cable removal did not clear the plug mark" >&2; exit 1; }
[ "$(cat "$tmp/anchor" 2>/dev/null)" = 92 ] || { echo "test-charge: cable removal cleared the full anchor" >&2; exit 1; }

# A new cable at finish makes the mark again and updates the anchor to the
# gauge percent at this finish; below 4.0 V removes only the mark.
printf '{"battery":{"percent":95,"status":"Not charging","charging":false,"full_latched":false}}\n' > "$tmp/power.json"
write_state 4170000 0 1 1 1 CONSTANT_CURRENT
sleep 2
[ -f "$tmp/charged" ] || { echo "test-charge: new cable did not set the plug mark" >&2; exit 1; }
[ "$(cat "$tmp/anchor" 2>/dev/null)" = 95 ] || { echo "test-charge: a new finish did not update the full anchor" >&2; exit 1; }
write_state 3999000 0 1 1 1 CONSTANT_CURRENT
sleep 2
[ ! -f "$tmp/charged" ] || { echo "test-charge: below 4.0 V did not clear the plug mark" >&2; exit 1; }
[ "$(cat "$tmp/anchor" 2>/dev/null)" = 95 ] || { echo "test-charge: below 4.0 V cleared the full anchor" >&2; exit 1; }

# Rising above 4.0 V while finish stays set must not flicker the mark back on.
write_state 4020000 0 1 1 1 CONSTANT_CURRENT
sleep 2
[ ! -f "$tmp/charged" ] || { echo "test-charge: plug mark came back before a new finish" >&2; exit 1; }
write_state 4020000 0 0 1 1 CONSTANT_CURRENT
sleep 2
write_state 4020000 0 1 1 1 CONSTANT_CURRENT
sleep 2
[ -f "$tmp/charged" ] || { echo "test-charge: a new finish did not set the plug mark" >&2; exit 1; }

[ "$(cat "$tmp/ceiling")" = 650000 ] || { echo "test-charge: final ceiling is not the old one" >&2; exit 1; }
grep -q "ceiling 70000 uA" "$tmp/charge.log" || { echo "test-charge: step was not logged" >&2; exit 1; }

echo "test-charge: ok"
