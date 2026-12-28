#!/bin/sh
# test-flavour-boot: flashing another vPod flavour updates the startup boot
# preference while the vPod drive (the card data) stays.
#
# Drives S90conduit's own seed-update step against a throwaway /data and seed
# folder. Covers Iridium Full -> single, single -> single, single -> Full,
# an on-device flavour edit overridden by a flash, a same-flavour update that
# keeps the owner's contract, an explicitly seeded default mode, a missing
# legacy contract, and iridium-flavour's mode recording.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
data=$tmp/data/podium
seed=$tmp/share/seed

# Run S90conduit's seed-update step on this folder.
sed -n '/^    SEED=\/usr\/share\/podium\/seed$/,/^    fi$/p' "$here/../S90conduit" |
    sed "s#/data/podium#$data#g; s#/usr/share/podium#$tmp/share#g; s#/dev/kmsg#$tmp/kmsg#g" >"$tmp/step.sh"
grep -q 'flashed flavour' "$tmp/step.sh" || fail "the flavour step was not found in S90conduit"

command -v sha256sum >/dev/null || {
    mkdir "$tmp/bin"
    printf '#!/bin/sh\nexec shasum -a 256 "$@"\n' >"$tmp/bin/sha256sum"
    chmod +x "$tmp/bin/sha256sum"
    PATH=$tmp/bin:$PATH
}

# make_package NAME FILE=TEXT...: write one package's seed and SUMS/STAMP.
make_package() {
    rm -rf "$seed"
    mkdir -p "$seed/podium"
    pk_name=$1
    shift
    for f do
        mkdir -p "$(dirname "$seed/podium/${f%%=*}")"
        printf '%s\n' "${f#*=}" >"$seed/podium/${f%%=*}"
    done
    (cd "$seed/podium" && find . -type f | sed 's#^./##' | LC_ALL=C sort |
        xargs sha256sum | sed 's#  # #') >"$seed/SUMS"
    echo "$pk_name" >"$seed/STAMP"
}
step() { sh -eu "$tmp/step.sh"; }
expect_file() { [ "$(cat "$1" 2>/dev/null || :)" = "$2" ] || fail "$3 (got '$(cat "$1" 2>/dev/null || :)' want '$2')"; }

# --- Iridium Full installed, the owner chose Rockbox ------------------------
make_package full-1 'experience=systems=reprise,rockbox,classic,desktop' \
    'guest/osos.bin=osos-1' 'disk/placeholder=seed'
step
mkdir -p "$data/disk"
printf '%s\n' 'music' >"$data/disk/song.mp3"
printf '%s\n' 'rockbox:ipod6g' >"$data/mode"
: >"$data/autoboot"
expect_file "$data/experience" 'systems=reprise,rockbox,classic,desktop' 'full contract was not installed'

# Flash a single-firmware RepriseOS package over it.
make_package reprise-1.2 'experience=single=reprise' 'guest/osos.bin=osos-2'
step
expect_file "$data/experience" 'single=reprise' 'the flashed single-firmware contract did not replace the old one'
expect_file "$data/mode" 'reprise' 'the startup boot preference did not follow the RepriseOS package'
[ ! -e "$data/autoboot" ] || fail "the old Start Last prefence survived the flavour change"
expect_file "$data/disk/song.mp3" 'music' 'the vPod drive was touched by the flash'
expect_file "$data/guest/osos.bin" 'osos-2' 'the package seed was not installed'

# Flash another single firmware, PodBox, over RepriseOS.
make_package podbox-1.2 'experience=single=rockbox:podbox' 'guest/osos.bin=osos-3'
step
expect_file "$data/experience" 'single=rockbox:podbox' 'PodBox contract missing after flash'
expect_file "$data/mode" 'rockbox:podbox' 'PodBox startup preference missing after flash'
expect_file "$data/disk/song.mp3" 'music' 'the vPod drive was touched by the PodBox flash'

# Owner switches flavour on the device (or edits the contract), then flashes
# Iridium Full: the flash must win and return to the launcher.
printf '%s\n' '# iridium-flavour: preset=vpod-classic' 'single=classic' >"$data/experience"
printf '%s\n' 'classic' >"$data/mode"
: >"$data/autoboot"
make_package full-2 'experience=systems=reprise,rockbox,classic,desktop' 'guest/osos.bin=osos-4'
step
expect_file "$data/experience" 'systems=reprise,rockbox,classic,desktop' 'flashing Full did not restore the Full contract'
[ -f "$data/mode" ] && [ ! -s "$data/mode" ] || fail "flashing Full did not clear the remembered mode"
[ ! -e "$data/autoboot" ] || fail "flashing Full did not return to the launcher"
expect_file "$data/disk/song.mp3" 'music' 'the vPod drive was touched by the Full flash'

# A same-flavour update keeps the owner's contract edits and start choice.
printf '%s\n' 'systems=reprise,rockbox,classic,desktop' 'label=Mine' >"$data/experience"
printf '%s\n' 'reprise' >"$data/mode"
: >"$data/autoboot"
make_package full-3 'experience=systems=reprise,rockbox,classic,desktop' 'guest/osos.bin=osos-5'
step
grep -qxF 'label=Mine' "$data/experience" || fail "a same-flavour update dropped the owner contract edit"
expect_file "$data/mode" 'reprise' 'a same-flavour update dropped the remembered mode'
[ -f "$data/autoboot" ] || fail "a same-flavour update dropped Start Last iPod"

# A package with an explicit default mode (no single) sets it on a flavour change.
printf '%s\n' 'single=classic' >"$data/experience"
printf '%s\n' 'classic' >"$data/mode"
: >"$data/autoboot"
make_package full-default 'experience=systems=reprise,rockbox,classic,desktop' \
    'mode=rockbox:ipod6g' 'autoboot='
step
expect_file "$data/experience" 'systems=reprise,rockbox,classic,desktop' 'default-mode contract missing'
expect_file "$data/mode" 'rockbox:ipod6g' 'seeded default mode was not adopted'
[ -f "$data/autoboot" ] || fail "seeded default mode did not keep Start Last iPod on"

# A fresh card's first single-firmware boot records its preference too.
rm -rf "$tmp/data" "$tmp/share"
make_package reprise-fresh 'experience=single=reprise' 'guest/osos.bin=osos-6'
step
expect_file "$data/experience" 'single=reprise' 'fresh single-firmware contract missing'
expect_file "$data/mode" 'reprise' 'fresh single-firmware mode was not recorded'
[ ! -e "$data/autoboot" ] || fail "fresh single-firmware package turned Start Last on"

# A legacy package with no contract flashed over a single firmware returns to
# the full selector and removes the old contract.
printf '%s\n' 'single=classic' >"$data/experience"
printf '%s\n' 'classic' >"$data/mode"
: >"$data/autoboot"
make_package legacy 'guest/osos.bin=osos-7'
step
[ ! -e "$data/experience" ] || fail "a legacy Full package kept the old single contract"
[ -f "$data/mode" ] && [ ! -s "$data/mode" ] || fail "a legacy Full package did not clear the remembered mode"
[ ! -e "$data/autoboot" ] || fail "a legacy Full package kept Start Last on"

# --- iridium-flavour records the startup preference on a live switch ---------
fr=$tmp/flavour
mkdir -p "$fr/data/podium"
runf() { IRIDIUM_ROOT=$fr IRIDIUM_CID=TESTCID sh "$here/../iridium-flavour" "$@" >"$tmp/f.out" 2>&1; }
runf set vpod-reprise || { cat "$tmp/f.out"; fail "flavour set vpod-reprise failed"; }
expect_file "$fr/data/podium/mode" 'reprise' 'iridium-flavour did not record the RepriseOS mode'
[ ! -e "$fr/data/podium/autoboot" ] || fail "iridium-flavour added an autoboot marker"
: >"$fr/data/podium/autoboot"
runf set vpod-podbox || { cat "$tmp/f.out"; fail "flavour set vpod-podbox failed"; }
expect_file "$fr/data/podium/mode" 'rockbox:podbox' 'iridium-flavour did not update the PodBox mode'
[ -f "$fr/data/podium/autoboot" ] || fail "iridium-flavour dropped a single-to-single autostart"
runf set iridium || { cat "$tmp/f.out"; fail "flavour set iridium failed"; }
[ -f "$fr/data/podium/mode" ] && [ ! -s "$fr/data/podium/mode" ] || fail "iridium-flavour did not clear the mode on return to Full"
[ ! -e "$fr/data/podium/autoboot" ] || fail "iridium-flavour did not clear autostart on return to Full"
: >"$fr/data/podium/autoboot"
runf set iridium || { cat "$tmp/f.out"; fail "flavour set iridium twice failed"; }
[ -f "$fr/data/podium/autoboot" ] || fail "setting the same Full flavour dropped autostart"

echo "test-flavour-boot: PASS"
