#!/bin/sh
# test-iridium-flavour: host test for firmware/poc/iridium-flavour.
#
# Drives the CLI against a throwaway IRIDIUM_ROOT, so no player file is
# touched. Checks the nine preset contracts against EXPERIENCE_PRESETS in
# firmware/make-flash-package.py (hardcoded below: the iridium preset is the
# full selector with the desktop, as staged on the Y2), the Rockbox build
# override, current-preset detection and hints, splash preservation, the
# onboarding request/skip markers, and the lock-guarded restart.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tool=$here/../iridium-flavour
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }
TEST_CID=0353445355313647
OUT=$tmp/out

# Run the tool on root $1 with the other arguments; its output goes to $OUT.
run() {
    r=$1
    shift
    IRIDIUM_ROOT=$r IRIDIUM_CID=$TEST_CID sh "$tool" "$@" > "$OUT" 2>&1
}

# 0 when the last output has exactly the line $1.
has() {
    grep -qxF -- "$1" "$OUT"
}

# The key=value lines the builder's stage_experience() writes for each preset
# (same order as make-flash-package.py EXPERIENCE_PRESETS, plus the desktop
# and ipod/rockbox presets).
expected() {
    e_preset=$1
    e_rb=${2:-}
    case "$e_preset" in
    iridium)
        printf '%s\n' "systems=reprise,rockbox,classic,desktop" \
            "desktop=yes" "reborn=no" "remote=yes" "packages=yes" \
            "youtube=yes" "wireless=yes"
        ;;
    ipod|vpod-reprise)
        printf '%s\n' "single=reprise" "systems=reprise" \
            "desktop=no" "reborn=no" "remote=yes" "packages=no" \
            "youtube=yes" "wireless=yes"
        ;;
    rockbox)
        if [ -n "$e_rb" ] && [ "$e_rb" != stock ]; then
            printf '%s\n' "single=rockbox:$e_rb" "systems=rockbox:$e_rb"
        else
            printf '%s\n' "single=rockbox" "systems=rockbox"
        fi
        printf '%s\n' "desktop=no" "reborn=no" "remote=yes" "packages=no" \
            "youtube=yes" "wireless=yes"
        ;;
    desktop)
        printf '%s\n' "single=desktop" "systems=desktop" \
            "desktop=yes" "reborn=no" "remote=yes" "packages=yes" \
            "youtube=yes" "wireless=yes"
        ;;
    vpod-rockbox)
        printf '%s\n' "single=rockbox:ipod6g" "systems=rockbox:ipod6g" \
            "desktop=no" "reborn=no" "remote=yes" "packages=no" \
            "youtube=yes" "wireless=yes"
        ;;
    vpod-podbox)
        printf '%s\n' "single=rockbox:podbox" "systems=rockbox:podbox" \
            "desktop=no" "reborn=no" "remote=yes" "packages=no" \
            "youtube=yes" "wireless=yes"
        ;;
    vpod-rockpod)
        printf '%s\n' "single=rockbox:rockpod" "systems=rockbox:rockpod" \
            "desktop=no" "reborn=no" "remote=yes" "packages=no" \
            "youtube=yes" "wireless=yes"
        ;;
    vpod-classic)
        printf '%s\n' "single=classic" "systems=classic" \
            "desktop=no" "reborn=no" "remote=yes" "packages=no" \
            "youtube=yes" "wireless=yes"
        ;;
    *)
        echo "test bug: unknown expected preset $e_preset" >&2
        return 1
        ;;
    esac
}

# Compare the contract written in root $1 with preset $2 (Rockbox build $3).
compare_contract() {
    c_r=$1
    c_p=$2
    c_rb=${3:-}
    exp=$tmp/expected.$$
    act=$tmp/actual.$$
    expected "$c_p" "$c_rb" > "$exp"
    grep -v '^#' "$c_r/data/podium/experience" | grep -v '^$' > "$act"
    if ! diff -u "$exp" "$act"; then
        rm -f "$exp" "$act"
        fail "contract for $c_p${c_rb:+ ($c_rb)} does not match"
    fi
    rm -f "$exp" "$act"
}

# --- list has every preset; an empty root has no current one -------------
r=$tmp/empty
mkdir -p "$r/data/podium"
run "$r" list || { cat "$OUT"; fail "list failed on an empty root"; }
for p in iridium ipod rockbox desktop vpod-reprise vpod-rockbox vpod-podbox vpod-rockpod vpod-classic; do
    grep -q "^  $p " "$OUT" || fail "list is missing $p"
done
if grep -q '^\*' "$OUT"; then
    fail "list marked a preset with no experience file"
fi
run "$r" show || { cat "$OUT"; fail "show failed on an empty root"; }
has 'flavour: none (no experience file; legacy full Iridium)' ||
    fail "show did not report a missing experience file"

# --- every preset writes its exact contract --------------------------------
for p in iridium ipod rockbox desktop vpod-reprise vpod-rockbox vpod-podbox vpod-rockpod vpod-classic; do
    r=$tmp/set-$p
    mkdir -p "$r"
    if ! run "$r" set "$p"; then
        cat "$OUT"
        fail "set $p failed"
    fi
    [ -f "$r/data/podium/experience" ] || fail "set $p wrote no experience file"
    compare_contract "$r" "$p"
    grep -qxF "# iridium-flavour: preset=$p" "$r/data/podium/experience" ||
        fail "set $p wrote no preset hint"
    [ -z "$(find "$r/data/podium" -name '*.new.*' -print)" ] ||
        fail "set $p left a temporary file behind"
    # show names exactly the preset that was set
    run "$r" show || { cat "$OUT"; fail "show failed after set $p"; }
    has "flavour: $p" || { cat "$OUT"; fail "show did not name $p"; }
    # list marks it, and nothing else
    run "$r" list || { cat "$OUT"; fail "list failed after set $p"; }
    grep -q "^\* $p " "$OUT" || fail "list did not mark $p"
    marks=$(grep -c '^\*' "$OUT" || :)
    [ "$marks" = 1 ] || fail "list marked $marks presets after set $p"
done

# --- Rockbox slot build: rockbox --rockbox-build ID --------------------------
r=$tmp/set-rb-podbox
mkdir -p "$r"
run "$r" set rockbox --rockbox-build podbox || { cat "$OUT"; fail "set rockbox --rockbox-build podbox failed"; }
compare_contract "$r" rockbox podbox
grep -qxF '# iridium-flavour: rockbox-build=podbox' "$r/data/podium/experience" ||
    fail "no rockbox-build hint"
run "$r" show || { cat "$OUT"; fail "show failed for rockbox build"; }
has 'flavour: rockbox --rockbox-build podbox' || { cat "$OUT"; fail "show did not name the rockbox build"; }
has 'also: vpod-podbox' || { cat "$OUT"; fail "show did not list the vpod-podbox alias"; }
has 'rockbox slot: rockbox:podbox' || { cat "$OUT"; fail "show did not report the Rockbox slot"; }
run "$r" list || { cat "$OUT"; fail "list failed for rockbox build"; }
grep -q '^\* rockbox ' "$OUT" || fail "list did not mark rockbox with the build"

r=$tmp/set-rb-stock
mkdir -p "$r"
run "$r" set rockbox --rockbox-build stock || { cat "$OUT"; fail "set rockbox --rockbox-build stock failed"; }
compare_contract "$r" rockbox stock
if grep -q '^# iridium-flavour: rockbox-build=' "$r/data/podium/experience"; then
    fail "stock build should not write a rockbox-build hint"
fi
run "$r" show || { cat "$OUT"; fail "show failed for stock rockbox"; }
has 'flavour: rockbox' || { cat "$OUT"; fail "stock show did not name rockbox"; }

# --- identical presets are reported as aliases, not invented differences ---
r=$tmp/alias
mkdir -p "$r"
run "$r" set vpod-reprise || { cat "$OUT"; fail "set vpod-reprise failed"; }
run "$r" show || { cat "$OUT"; fail "show failed for vpod-reprise"; }
has 'flavour: vpod-reprise' || { cat "$OUT"; fail "alias primary wrong"; }
has 'also: ipod' || { cat "$OUT"; fail "ipod alias missing"; }

r=$tmp/alias2
mkdir -p "$r"
run "$r" set vpod-podbox || { cat "$OUT"; fail "set vpod-podbox failed"; }
run "$r" show || { cat "$OUT"; fail "show failed for vpod-podbox"; }
has 'flavour: vpod-podbox' || { cat "$OUT"; fail "vpod-podbox primary missing"; }
has 'also: rockbox --rockbox-build podbox' || { cat "$OUT"; fail "rockbox alias missing for vpod-podbox"; }

# --- bad input is refused ---------------------------------------------------
if run "$r" set nope; then fail "unknown preset accepted"; fi
if run "$r" set ipod --rockbox-build podbox; then fail "--rockbox-build accepted for ipod"; fi
if run "$r" set rockbox --rockbox-build Pod_Box; then fail "invalid Rockbox build id accepted"; fi
if run "$r" set; then fail "set with no preset accepted"; fi
if run "$r" bogus; then fail "unknown command accepted"; fi

# --- splash is kept, a stale hint is ignored --------------------------------
r=$tmp/splash
mkdir -p "$r/data/podium"
printf '%s\n' 'splash=splash.fb' 'systems=reprise' > "$r/data/podium/experience"
run "$r" set iridium || { cat "$OUT"; fail "set iridium with a splash line failed"; }
grep -qxF 'splash=splash.fb' "$r/data/podium/experience" || fail "splash line was dropped"
run "$r" show || { cat "$OUT"; fail "show failed after splash set"; }
has 'flavour: iridium' || { cat "$OUT"; fail "show did not name iridium after splash set"; }
# Hand-edit the contract under the hint: the hint is stale and show says custom.
printf '%s\n' '# iridium-flavour: preset=iridium' 'systems=reprise,rockbox,classic' \
    'desktop=no' 'reborn=no' 'remote=yes' 'packages=yes' 'youtube=yes' 'wireless=yes' \
    > "$r/data/podium/experience"
run "$r" show || { cat "$OUT"; fail "show failed on a hand-edited contract"; }
has 'flavour: custom' || { cat "$OUT"; fail "stale hint was trusted"; }

# --- the launcher comes back with Iridium Full -------------------------------
# A one-firmware player may have "Start Last iPod" on; on the way to the full
# selector it goes off. A player that already is the selector keeps its choice.
r=$tmp/launcher
mkdir -p "$r/data/podium"
run "$r" set vpod-podbox || { cat "$OUT"; fail "set vpod-podbox failed"; }
: > "$r/data/podium/autoboot"
run "$r" set vpod-rockpod || { cat "$OUT"; fail "set vpod-rockpod failed"; }
[ -e "$r/data/podium/autoboot" ] || fail "a change between two firmwares switched Start Last iPod off"
run "$r" set iridium || { cat "$OUT"; fail "set iridium failed"; }
[ ! -e "$r/data/podium/autoboot" ] || fail "Iridium Full would start the old firmware, not its launcher"
: > "$r/data/podium/autoboot"
run "$r" set iridium || { cat "$OUT"; fail "set iridium twice failed"; }
[ -e "$r/data/podium/autoboot" ] || fail "setting the same flavour dropped the owner's Start Last iPod"

# --- onboarding request and skip -------------------------------------------
r=$tmp/onboard
mkdir -p "$r/data/podium" "$r/data/iridium"
printf '%s\n' "Ryan's Y2" > "$r/data/iridium/vpod-name"
printf '%s\n' 'OLD-CARD' > "$r/data/podium/card-announced"
run "$r" onboard || { cat "$OUT"; fail "onboard failed"; }
grep -q 'onboarding requested' "$OUT" || fail "onboard said nothing"
[ -f "$r/data/podium/onboarding-force" ] || fail "onboard wrote no force marker"
run "$r" show || { cat "$OUT"; fail "show failed after onboard"; }
has 'onboarding: requested (next conduit start)' || { cat "$OUT"; fail "show did not report the onboarding request"; }
run "$r" onboard --fresh || { cat "$OUT"; fail "onboard --fresh failed"; }
[ -f "$r/data/podium/onboarding-force" ] || fail "onboard --fresh lost the force marker"
[ ! -e "$r/data/iridium/vpod-name" ] || fail "onboard --fresh kept the cached name"
[ ! -e "$r/data/podium/card-announced" ] || fail "onboard --fresh kept the card announcement"
printf '%s\n' "Ryan's Y2" > "$r/data/iridium/vpod-name"
run "$r" skip-onboarding || { cat "$OUT"; fail "skip-onboarding failed"; }
[ ! -e "$r/data/podium/onboarding-force" ] || fail "skip-onboarding kept the force marker"
[ "$(cat "$r/data/podium/card-announced" 2>/dev/null || :)" = "$TEST_CID" ] ||
    fail "skip-onboarding did not record the card CID"
grep -q 'card marked as seen' "$OUT" || fail "skip-onboarding gave no seen note"
run "$r" show || { cat "$OUT"; fail "show failed after skip-onboarding"; }
has 'onboarding: none' || { cat "$OUT"; fail "show still reports onboarding"; }

# Without a cached name the card cannot skip naming, and it is not announced.
r=$tmp/skip-noname
mkdir -p "$r/data/podium" "$r/data/iridium"
: > "$r/data/podium/onboarding-force"
: > "$r/data/podium/onboarding"
run "$r" skip-onboarding || { cat "$OUT"; fail "skip-onboarding without a name failed"; }
[ ! -e "$r/data/podium/onboarding-force" ] || fail "skip-onboarding kept the force marker"
[ ! -e "$r/data/podium/card-announced" ] || fail "skip-onboarding announced a card with no name"
[ -f "$r/data/podium/onboarding" ] || fail "skip-onboarding removed a pending card setup"
grep -q 'pending' "$OUT" || fail "skip-onboarding hid the pending card setup"
grep -q 'no cached player name' "$OUT" || fail "skip-onboarding hid the missing name"

# A known card needs no onboarding request after a flavour swap.
r=$tmp/known
mkdir -p "$r/data/podium" "$r/data/iridium"
run "$r" set vpod-podbox || { cat "$OUT"; fail "set vpod-podbox failed"; }
printf '%s\n' "$TEST_CID" > "$r/data/podium/card-announced"
run "$r" show || { cat "$OUT"; fail "show failed on a known card"; }
has '  card announced: yes (this card)' || { cat "$OUT"; fail "show did not match the announced card"; }
has 'onboarding: none' || { cat "$OUT"; fail "unexpected onboarding request"; }

# --- restart: refuses a held lock, runs S90conduit detached with --force -----
r=$tmp/restart
mkdir -p "$r/data/podium" "$r/etc/init.d"
stub=$r/etc/init.d/S90conduit
cat > "$stub" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$FAKE_INIT_LOG"
EOF
chmod 755 "$stub"
printf '%s\n' 'other-agent task 123' > "$r/data/podium/LOCK"
log=$tmp/init.log
FAKE_INIT_LOG=$log
export FAKE_INIT_LOG
if run "$r" restart; then
    cat "$OUT"
    fail "restart ignored the device lock"
fi
grep -q 'device lock is held' "$OUT" || fail "restart lock message missing"
[ ! -e "$log" ] || fail "restart ran the init script while the lock was held"
run "$r" restart --force || { cat "$OUT"; fail "restart --force failed"; }
grep -q 'requested a conduit restart' "$OUT" || fail "restart said nothing"
i=0
while [ ! -s "$log" ] && [ "$i" -lt 100 ]; do
    sleep 0.1
    i=$((i + 1))
done
[ "$(cat "$log" 2>/dev/null || :)" = "restart" ] || fail "init script was not called with restart"
rm -f "$r/data/podium/LOCK" "$log"
run "$r" restart || { cat "$OUT"; fail "restart without a lock failed"; }
i=0
while [ ! -s "$log" ] && [ "$i" -lt 100 ]; do
    sleep 0.1
    i=$((i + 1))
done
[ "$(cat "$log" 2>/dev/null || :)" = "restart" ] || fail "unlocked restart did not call the init script"

echo "test-iridium-flavour: PASS (9 presets, Rockbox slot, state, restart)"
