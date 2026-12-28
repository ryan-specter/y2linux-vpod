#!/bin/sh
# test-profile: exercise iridium-profile card<->internal sync, host/guest
# snapshots, card swap, rename -> drive label and keychain restore calls without
# a player. The vPod drive is a temporary directory (GUEST_DIR override).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cp "$here/../iridium-profile" "$tmp/iridium-profile"
chmod +x "$tmp/iridium-profile"

# Fake encrypted keychain: logs each call and answers present/restore/save.
cat > "$tmp/keychain" <<'SH'
#!/bin/sh
echo "$1" >> "$KEYCHAIN_LOG"
case "${1:-}" in
restore) echo "restored keychain"; exit 0 ;;
save) echo "saved keychain"; exit 0 ;;
present) [ -e "$KEYCHAIN_PRESENT" ] && exit 0 || exit 1 ;;
esac
exit 0
SH
chmod +x "$tmp/keychain"
cat > "$tmp/fatlabel" <<'SH'
#!/bin/sh
case "${1:-}" in
derive)
    # The test only needs uppercase, 11-char truncation for its names.
    printf '%s\n' "$2" | tr 'a-z' 'A-Z' | cut -c1-11
    ;;
set)
    printf '%s\n' "$2" > "$FATLABEL_STATE"
    printf '%s\n' "$2"
    ;;
name)
    label=$(printf '%s\n' "$2" | tr 'a-z' 'A-Z' | cut -c1-11)
    printf '%s\n' "$label" > "$FATLABEL_STATE"
    printf '%s\n' "$label"
    ;;
get)
    if [ -s "$FATLABEL_STATE" ]; then cat "$FATLABEL_STATE"; else echo IPOD; fi
    ;;
esac
SH
chmod +x "$tmp/fatlabel"

sd=$tmp/sd
internal=$tmp/internal
state=$tmp/state
tz=$tmp/TZ
drive=$tmp/drive
keylog=$tmp/keychain.log
export KEYCHAIN_LOG="$keylog" KEYCHAIN_PRESENT="$tmp/keychain.present"
export FATLABEL_STATE="$tmp/fatlabel.state"
mkdir -p "$sd" "$state" "$drive/iPod_Control/Device" \
         "$drive/iPod_Control/iTunes" "$drive/Reprise/Data/Extensions/demo/.settings" \
         "$drive/.rockbox" "$drive/.rockbox-ipod6g"

printf 'orig-cfw\n' > "$drive/iPod_Control/Device/CFWPreferences"
printf 'orig-cfw-bak\n' > "$drive/iPod_Control/Device/CFWPreferences.bak"
printf 'orig-prefs\n' > "$drive/iPod_Control/Device/Prefs"
printf 'orig-apple-prefs\n' > "$drive/iPod_Control/Device/Preferences"
printf 'orig-itunes\n' > "$drive/iPod_Control/iTunes/iTunesPrefs"
printf 'Old iPod\n' > "$drive/iPod_Control/iTunes/vpod-name"
printf 'orig-ext\n' > "$drive/Reprise/Data/Extensions/demo/.settings/a"
printf 'orig-rb\n' > "$drive/.rockbox/config.cfg"
printf 'orig-fixed\n' > "$drive/.rockbox/fixed.cfg"
printf 'orig-6g\n' > "$drive/.rockbox-ipod6g/config.cfg"
printf 'auto\n' > "$state/theme"
printf 'Old iPod\n' > "$state/vpod-name"
printf '16\n' > "$state/brightness"
printf 'off\n' > "$state/click"
printf 'GMT0\n' > "$state/timezone"
printf '51.5\n' > "$state/tz-lat"
printf '20\n' > "$state/volume"
printf 'on\n' > "$state/upscale"
printf 'default\n' > "$state/rb-usb-fork"
printf 'GMT0\n' > "$tz"

now=100
run_profile() {
    _sd=${PROFILE_SD:-$sd}
    IRIDIUM_PROFILE_SD="$_sd" IRIDIUM_PROFILE_INTERNAL="$internal" \
    IRIDIUM_HOST_STATE="$state" IRIDIUM_TZ_FILE="$tz" \
    IRIDIUM_PROFILE_GUEST_DIR="$drive" IRIDIUM_KEYCHAIN_BIN="$tmp/keychain" \
    IRIDIUM_FATLABEL_BIN="$tmp/fatlabel" IRIDIUM_PROFILE_LOG="$tmp/profile.log" \
    IRIDIUM_PROFILE_PREFS_SEED="$here/../Preferences.seed" \
    IRIDIUM_PROFILE_ID="vpod-test" IRIDIUM_PROFILE_NOW="$now" \
    "$tmp/iridium-profile" "$@"
}

card=$sd/.vpod/profile

# 1. No profile anywhere: restore adopts the drive and host into a new profile
# and seeds the card.
[ "$(run_profile restore)" = "created" ] || fail "first restore result"
[ "$(cat "$internal/id")" = "vpod-test" ] || fail "internal id"
[ "$(cat "$card/id")" = "vpod-test" ] || fail "card id"
[ "$(cat "$internal/updated")" = "100" ] || fail "internal updated"
[ "$(cat "$card/guest/iPod_Control/Device/CFWPreferences")" = "orig-cfw" ] || fail "guest CFW snapshot"
[ "$(cat "$card/guest/iPod_Control/Device/CFWPreferences.bak")" = "orig-cfw-bak" ] || fail "guest CFW bak"
[ "$(cat "$card/guest/iPod_Control/Device/Preferences")" = "orig-apple-prefs" ] || fail "Apple Preferences snapshot"
[ "$(cat "$card/guest/Reprise/Data/Extensions/demo/.settings/a")" = "orig-ext" ] || fail "Reprise extension settings"
[ "$(cat "$card/guest/.rockbox/config.cfg")" = "orig-rb" ] || fail "Rockbox config"
[ "$(cat "$card/guest/.rockbox/fixed.cfg")" = "orig-fixed" ] || fail "Rockbox fixed config"
[ "$(cat "$card/guest/.rockbox-ipod6g/config.cfg")" = "orig-6g" ] || fail "Rockbox 6G config"
[ "$(cat "$card/guest/iPod_Control/iTunes/iTunesPrefs")" = "orig-itunes" ] || fail "iTunesPrefs"
[ "$(cat "$card/host/state/theme")" = "auto" ] || fail "host theme snapshot"
[ "$(cat "$card/host/TZ")" = "GMT0" ] || fail "host TZ snapshot"
[ ! -e "$card/host/state/brightness" ] || fail "host brightness must not be persisted"
grep -q restore "$keylog" || fail "keychain restore not called on first restore"

# 2. A different microSD (other profile id, newer stamp) replaces the internal
# store, host settings and the guest settings on the drive.
printf 'other-vpod\n' > "$card/id"
printf '200\n' > "$card/updated"
printf 'dark\n' > "$card/host/state/theme"
printf 'EST5EDT\n' > "$card/host/state/timezone"
printf 'EST5EDT\n' > "$card/host/TZ"
printf 'card-cfw\n' > "$card/guest/iPod_Control/Device/CFWPreferences"
printf 'card-prefs\n' > "$card/guest/iPod_Control/Device/Prefs"
printf 'card-apple-prefs\n' > "$card/guest/iPod_Control/Device/Preferences"
printf 'card-ext\n' > "$card/guest/Reprise/Data/Extensions/demo/.settings/a"
printf 'card-rb\n' > "$card/guest/.rockbox/config.cfg"
printf 'Card iPod\n' > "$card/guest/iPod_Control/iTunes/vpod-name"
[ "$(run_profile restore)" = "card-to-internal" ] || fail "card change restore result"
[ "$(cat "$internal/id")" = "other-vpod" ] || fail "internal adopted card id"
[ "$(cat "$state/theme")" = "dark" ] || fail "host theme applied from card"
[ "$(cat "$state/brightness")" = "16" ] || fail "card brightness ignored"
[ "$(cat "$state/timezone")" = "EST5EDT" ] || fail "host timezone applied from card"
[ "$(cat "$tz")" = "EST5EDT" ] || fail "/etc/TZ applied from card"
[ "$(cat "$drive/iPod_Control/Device/CFWPreferences")" = "card-cfw" ] || fail "drive CFW applied from card"
[ "$(cat "$drive/iPod_Control/Device/Prefs")" = "card-prefs" ] || fail "drive Prefs applied from card"
[ "$(cat "$drive/iPod_Control/Device/Preferences")" = "card-apple-prefs" ] || fail "drive Apple Preferences applied from card"
[ "$(cat "$drive/Reprise/Data/Extensions/demo/.settings/a")" = "card-ext" ] || fail "drive extension settings applied"
[ "$(cat "$drive/.rockbox/config.cfg")" = "card-rb" ] || fail "drive Rockbox config applied"
[ "$(cat "$drive/iPod_Control/iTunes/vpod-name")" = "Card iPod" ] || fail "drive name applied from card"
[ "$(cat "$internal/host/state/theme")" = "dark" ] || fail "internal host snapshot replaced"

# 3. Internal newer than the card for the same id: internal wins and the card
# is updated from internal.
now=300
run_profile save-host >/dev/null
[ "$(cat "$card/updated")" = "300" ] || fail "save-host card updated"
[ ! -e "$card/host/state/brightness" ] || fail "save-host persisted brightness"
printf 'internal-theme\n' > "$state/theme"
printf 'internal-theme\n' > "$internal/host/state/theme"
printf 'internal-cfw\n' > "$internal/guest/iPod_Control/Device/CFWPreferences"
printf 'stale-theme\n' > "$card/host/state/theme"
printf 'stale-cfw\n' > "$card/guest/iPod_Control/Device/CFWPreferences"
printf '150\n' > "$card/updated"
printf 'dirty-drive\n' > "$drive/iPod_Control/Device/CFWPreferences"
touch -t 202601010200 "$internal/guest/iPod_Control/Device/CFWPreferences" \
                    "$card/guest/iPod_Control/Device/CFWPreferences"
touch -t 202601010100 "$drive/iPod_Control/Device/CFWPreferences"
now=400
[ "$(run_profile restore)" = "internal-to-card" ] || fail "stale card restore result"
[ "$(cat "$state/theme")" = "internal-theme" ] || fail "internal host settings applied"
[ "$(cat "$drive/iPod_Control/Device/CFWPreferences")" = "internal-cfw" ] || fail "internal guest settings applied"
[ "$(cat "$card/host/state/theme")" = "internal-theme" ] || fail "card refreshed from internal"
[ "$(cat "$card/guest/iPod_Control/Device/CFWPreferences")" = "internal-cfw" ] || fail "card guest refreshed"

# 4. Guest/host changes save to internal and clone back to the same card.
now=500
printf 'guest-new\n' > "$drive/iPod_Control/Device/CFWPreferences"
printf 'ext-new\n' > "$drive/Reprise/Data/Extensions/demo/.settings/a"
printf 'rb-new\n' > "$drive/.rockbox/config.cfg"
printf 'newtheme\n' > "$state/theme"
run_profile save >/dev/null
[ "$(cat "$internal/updated")" = "500" ] || fail "save internal updated"
[ "$(cat "$card/updated")" = "500" ] || fail "save card updated"
[ "$(cat "$card/guest/iPod_Control/Device/CFWPreferences")" = "guest-new" ] || fail "save card guest CFW"
[ "$(cat "$card/guest/Reprise/Data/Extensions/demo/.settings/a")" = "ext-new" ] || fail "save card extension settings"
[ "$(cat "$card/guest/.rockbox/config.cfg")" = "rb-new" ] || fail "save card Rockbox config"
[ "$(cat "$card/host/state/theme")" = "newtheme" ] || fail "save card theme"
[ ! -e "$card/host/state/brightness" ] || fail "save persisted brightness"

# 5. An iTunes rename on the drive updates the host name cache and the drive
# label on the next save.
now=600
printf 'iTunes Name\n' > "$drive/iPod_Control/iTunes/vpod-name"
run_profile save >/dev/null
[ "$(cat "$state/vpod-name")" = "iTunes Name" ] || fail "iTunes name adopted"
[ "$(cat "$state/vpod-label")" = "ITUNES NAME" ] || fail "drive label derived from iTunes name"
[ "$(cat "$FATLABEL_STATE")" = "ITUNES NAME" ] || fail "drive label set from iTunes name"
[ "$(cat "$card/guest/iPod_Control/iTunes/vpod-name")" = "iTunes Name" ] || fail "card guest name saved"
[ "$(cat "$card/host/state/vpod-label")" = "ITUNES NAME" ] || fail "card host label saved"

# 6. A blank microSD with the internal store present is seeded from internal
# and the drive receives the stored guest settings.
sd2=$tmp/sd2
mkdir -p "$sd2"
printf 'junk-drive\n' > "$drive/iPod_Control/Device/CFWPreferences"
touch -t 202601010050 "$drive/iPod_Control/Device/CFWPreferences"
printf 'blank\n' > "$state/theme"
now=700
[ "$(PROFILE_SD="$sd2" run_profile restore)" = "internal-to-card" ] || fail "blank card restore result"
[ "$(cat "$sd2/.vpod/profile/id")" = "other-vpod" ] || fail "blank card seeded id"
[ "$(cat "$sd2/.vpod/profile/guest/iPod_Control/Device/CFWPreferences")" = "guest-new" ] || fail "blank card seeded guest"
[ "$(cat "$state/theme")" = "newtheme" ] || fail "internal host theme restored to blank card session"
[ "$(cat "$state/brightness")" = "16" ] || fail "host brightness untouched"
[ "$(cat "$drive/iPod_Control/Device/CFWPreferences")" = "guest-new" ] || fail "drive guest settings restored from internal"
[ "$(cat "$sd2/.vpod/profile/updated")" = "600" ] || fail "blank card seeded updated stamp"

# 7. present tells the conduit whether the card carries a profile.
PROFILE_SD="$sd2" run_profile present || fail "present missed a card profile"
sd3=$tmp/sd3
mkdir -p "$sd3"
if PROFILE_SD="$sd3" run_profile present; then fail "present passed for a blank card"; fi

# 8. A card with a different id is never overwritten by save-host.
now=800
printf 'foreign\n' > "$sd2/.vpod/profile/id"
PROFILE_SD="$sd2" run_profile save-host >/dev/null
[ "$(cat "$sd2/.vpod/profile/id")" = "foreign" ] || fail "foreign card overwritten"
[ ! -e "$sd2/.vpod/profile/host/state/brightness" ] || fail "foreign card brightness written"

# 9. forget-guest clears drive preferences after an erase, keeping host state.
now=900
[ "$(run_profile forget-guest)" = "forgot-guest" ] || fail "forget-guest result"
[ -z "$(ls -A "$internal/guest")" ] || fail "guest snapshot not cleared"
[ -s "$internal/host/state/theme" ] || fail "host settings lost on forget-guest"
[ "$(cat "$internal/updated")" = "900" ] || fail "forget-guest stamp"
# The foreign card on sd2 is not touched by a forget-guest on the main card.
[ "$(cat "$sd2/.vpod/profile/id")" = "foreign" ] || fail "foreign card overwritten by save"
[ "$(cat "$sd2/.vpod/profile/guest/iPod_Control/Device/CFWPreferences")" = "guest-new" ] || fail "foreign card guest changed"

# 10. A fresh profile with no Preferences on the drive gets the known-good
# seed in the profile, the card and on the drive, so RepriseOS does not ask
# for the language at every start.
seed=$here/../Preferences.seed
unset PROFILE_SD 2>/dev/null || :
sd=$tmp/sd4; internal=$tmp/internal4; state=$tmp/state4; drive=$tmp/drive4; tz=$tmp/TZ4
mkdir -p "$sd" "$drive/iPod_Control/Device" "$drive/iPod_Control/iTunes" "$state"
card=$sd/.vpod/profile
printf 'GMT0\n' > "$tz"
now=1000
[ "$(run_profile restore)" = created ] || fail "seed restore result"
cmp -s "$internal/guest/iPod_Control/Device/Preferences" "$seed" || fail "missing Preferences not seeded in internal"
cmp -s "$card/guest/iPod_Control/Device/Preferences" "$seed" || fail "missing Preferences not seeded on card"
cmp -s "$drive/iPod_Control/Device/Preferences" "$seed" || fail "missing Preferences not seeded on drive"

# 11. Empty and all-zero Preferences in the profile, the card and on the
# drive are replaced by the seed on restore.
: > "$internal/guest/iPod_Control/Device/Preferences"
: > "$card/guest/iPod_Control/Device/Preferences"
: > "$drive/iPod_Control/Device/Preferences"
[ "$(run_profile restore)" = in-sync ] || fail "empty Preferences restore result"
cmp -s "$internal/guest/iPod_Control/Device/Preferences" "$seed" || fail "empty Preferences not seeded in internal"
cmp -s "$card/guest/iPod_Control/Device/Preferences" "$seed" || fail "empty Preferences not seeded on card"
cmp -s "$drive/iPod_Control/Device/Preferences" "$seed" || fail "empty Preferences not seeded on drive"
dd if=/dev/zero of="$internal/guest/iPod_Control/Device/Preferences" bs=2960 count=1 2>/dev/null
dd if=/dev/zero of="$card/guest/iPod_Control/Device/Preferences" bs=2960 count=1 2>/dev/null
dd if=/dev/zero of="$drive/iPod_Control/Device/Preferences" bs=2960 count=1 2>/dev/null
[ "$(run_profile restore)" = in-sync ] || fail "zero Preferences restore result"
cmp -s "$internal/guest/iPod_Control/Device/Preferences" "$seed" || fail "zero Preferences not seeded in internal"
cmp -s "$card/guest/iPod_Control/Device/Preferences" "$seed" || fail "zero Preferences not seeded on card"
cmp -s "$drive/iPod_Control/Device/Preferences" "$seed" || fail "zero Preferences not seeded on drive"

# 12. Save keeps a good profile Preferences when the drive has zeros, and
# the next restore writes it back to the drive.
good=$tmp/prefs-good
cp "$seed" "$good"
printf 'X' | dd of="$good" bs=1 seek=2 count=1 conv=notrunc 2>/dev/null
cp "$good" "$internal/guest/iPod_Control/Device/Preferences"
cp "$good" "$card/guest/iPod_Control/Device/Preferences"
dd if=/dev/zero of="$drive/iPod_Control/Device/Preferences" bs=2960 count=1 2>/dev/null
now=1300
run_profile save >/dev/null
cmp -s "$internal/guest/iPod_Control/Device/Preferences" "$good" || fail "save overwrote good internal Preferences"
cmp -s "$card/guest/iPod_Control/Device/Preferences" "$good" || fail "save overwrote good card Preferences"
[ "$(cat "$card/updated")" = "1300" ] || fail "save update stamp"
[ "$(run_profile restore)" = in-sync ] || fail "kept Preferences restore result"
cmp -s "$drive/iPod_Control/Device/Preferences" "$good" || fail "good Preferences not written back to drive"
# 13. The guest's own settings on the drive (its Preferences carry the
# backlight brightness and timer) are never reset by an older profile: a
# drive file newer than the profile is kept and folded into internal and card.
sd=$tmp/sd5; internal=$tmp/internal5; state=$tmp/state5; drive=$tmp/drive5; tz=$tmp/TZ5
mkdir -p "$sd" "$drive/iPod_Control/Device" "$drive/iPod_Control/iTunes" "$state" "$drive/.rockbox"
printf 'GMT0\n' > "$tz"
cp "$seed" "$drive/iPod_Control/Device/Preferences"
printf 'backlight:\n  brightness: 10\n' > "$drive/.rockbox/config.cfg"
touch -t 202601010101 "$drive/iPod_Control/Device/Preferences" "$drive/.rockbox/config.cfg"
now=2000
[ "$(run_profile restore)" = "created" ] || fail "brightness profile create"
card=$sd/.vpod/profile
# The guest saves a new brightness/timeout in Preferences and Rockbox's
# config while it runs after the last profile save.
printf 'X' | dd of="$drive/iPod_Control/Device/Preferences" bs=1 seek=2 count=1 conv=notrunc 2>/dev/null
printf 'backlight:\n  brightness: 8\n' > "$drive/.rockbox/config.cfg"
touch -t 202601020101 "$drive/iPod_Control/Device/Preferences" "$drive/.rockbox/config.cfg"
now=2050
[ "$(run_profile restore)" = "in-sync" ] || fail "guest-owned brightness restore result"
cp "$seed" "$tmp/new-prefs"
printf 'X' | dd of="$tmp/new-prefs" bs=1 seek=2 count=1 conv=notrunc 2>/dev/null
cmp -s "$tmp/new-prefs" "$drive/iPod_Control/Device/Preferences" || fail "drive Preferences were reset"
cmp -s "$drive/iPod_Control/Device/Preferences" "$internal/guest/iPod_Control/Device/Preferences" || fail "newer drive Preferences not folded into internal"
cmp -s "$drive/iPod_Control/Device/Preferences" "$card/guest/iPod_Control/Device/Preferences" || fail "newer drive Preferences not folded into card"
cmp -s "$drive/.rockbox/config.cfg" "$internal/guest/.rockbox/config.cfg" || fail "newer Rockbox config not folded into internal"
cmp -s "$drive/.rockbox/config.cfg" "$card/guest/.rockbox/config.cfg" || fail "newer Rockbox config not folded into card"
[ "$(cat "$card/updated")" = "2050" ] || fail "card updated from drive guest settings"
[ "$(cat "$internal/updated")" = "2050" ] || fail "internal updated from drive guest settings"
# A later boot with the folded profile does not overwrite it either.
now=2100
[ "$(run_profile restore)" = "in-sync" ] || fail "second guest-owned restore result"
cmp -s "$tmp/new-prefs" "$drive/iPod_Control/Device/Preferences" || fail "second restore reset drive Preferences"

# 14. A profile file that really is newer (same id) still reaches the drive,
# so a restored card can bring its setting back.
printf 'backlight-new\n' > "$internal/guest/.rockbox/config.cfg"
printf 'backlight-new\n' > "$card/guest/.rockbox/config.cfg"
touch -t 202601030101 "$internal/guest/.rockbox/config.cfg" "$card/guest/.rockbox/config.cfg"
printf 'card-old\n' > "$drive/.rockbox/config.cfg"
touch -t 202601030100 "$drive/.rockbox/config.cfg"
now=2200
[ "$(run_profile restore)" = "in-sync" ] || fail "newer profile restore result"
[ "$(cat "$drive/.rockbox/config.cfg")" = "backlight-new" ] || fail "newer profile setting did not reach the drive"

# 15. The Y2's BusyBox has no stat applet: file_time must still read mtimes
# through date -r. Hide stat and make date -r answer from the host stat.
real_stat=$(command -v stat)
real_date=$(command -v date)
mkdir -p "$tmp/nostat"
cat > "$tmp/nostat/stat" <<'SH'
#!/bin/sh
exit 127
SH
cat > "$tmp/nostat/date" <<SH
#!/bin/sh
if [ "\${1:-}" = -r ]; then
    if "$real_stat" -c %Y "\$2" >/dev/null 2>&1; then
        "$real_stat" -c %Y "\$2"
    else
        "$real_stat" -f %m "\$2"
    fi
    exit 0
fi
exec "$real_date" "\$@"
SH
chmod +x "$tmp/nostat/stat" "$tmp/nostat/date"
printf 'card-old\n' > "$drive/.rockbox/config.cfg"
touch -t 202601030100 "$drive/.rockbox/config.cfg"
touch -t 202601030101 "$internal/guest/.rockbox/config.cfg" "$card/guest/.rockbox/config.cfg"
now=2300
PATH="$tmp/nostat:$PATH" run_profile restore >/dev/null || fail "no-stat restore result"
[ "$(cat "$drive/.rockbox/config.cfg")" = "backlight-new" ] || fail "date -r fallback did not see the newer profile"
echo "profile tests passed"
