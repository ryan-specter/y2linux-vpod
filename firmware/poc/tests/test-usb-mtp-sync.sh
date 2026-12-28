#!/bin/sh
# test-usb-mtp-sync: MTP sync mode preference, Charge/Connect prompt, export
# lifecycle and library views (host test; no player needed).
#
# MTP sync mode is the third USB mode beside Default and Alternative. This
# checks the preference plumbing (podium-radio-ctl), the podium-usbd wiring
# (prompt, Connect, charge-only, no disk fallback, leave on cable out), the
# podium-usb mtp-sync on/off commands against a fixture gadget, the library
# views (Albums, Album Artists), and the guest/desktop rows that expose it.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
root=$(cd "$poc/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

ctl="$poc/podium-radio-ctl"
usbd="$poc/podium-usbd"
usb="$poc/podium-usb"
sh -n "$ctl" || fail "podium-radio-ctl has a syntax error"
sh -n "$usbd" || fail "podium-usbd has a syntax error"
sh -n "$usb" || fail "podium-usb has a syntax error"
sh -n "$poc/iridium-vpod" || fail "iridium-vpod has a syntax error"

# ---- the preference and the state lines -------------------------------------
export PODIUM_USB_PREF_FILE="$tmp/pref"
export PODIUM_USB_MTP_FILE="$tmp/mtp"
export PODIUM_CONFIG_ROOT="$tmp/config"
export PODIUM_USB_CABLE_ASK="$tmp/ask"
export PODIUM_USB_CABLE_ANSWER="$tmp/answer"
export PODIUM_USB_CABLE_SHOWN="$tmp/shown"
export PODIUM_USB_GUEST_PHASE="$tmp/phase"
export PODIUM_USB_GUEST_PROGRESS="$tmp/progress"
export PODIUM_POWER_JSON="$tmp/power"
run_ctl() { sh "$ctl" "$@"; }

[ "$(run_ctl usb-state | cut -f3)" = guest ] || fail "default usb-state pref is not guest"
[ "$(run_ctl usb-cable-state | sed -n 's/^pref\t//p')" = guest ] ||
    fail "default cable pref is not guest"

run_ctl usb-prefer mtp >/dev/null || fail "usb-prefer mtp failed"
[ -e "$tmp/mtp" ] && [ ! -e "$tmp/pref" ] || fail "mtp marker was not set alone"
[ "$(run_ctl usb-state | cut -f3)" = mtp ] || fail "usb-state did not report mtp"
[ "$(run_ctl usb-cable-state | sed -n 's/^pref\t//p')" = mtp ] ||
    fail "usb-cable-state did not report mtp"

run_ctl usb-prefer linux >/dev/null || fail "usb-prefer linux failed"
[ -e "$tmp/pref" ] && [ ! -e "$tmp/mtp" ] || fail "linux marker was not set alone"
run_ctl usb-prefer guest >/dev/null || fail "usb-prefer guest failed"
[ ! -e "$tmp/pref" ] && [ ! -e "$tmp/mtp" ] || fail "guest did not clear both markers"
run_ctl usb-prefer mtp >/dev/null || fail "usb-prefer mtp (second) failed"

# ---- podium-usbd wiring -----------------------------------------------------
for pat in \
    'usb_pref_is_mtp()' \
    'enter_mtp()' \
    'leave_mtp()' \
    'USB cable: Connect from the guest; entering MTP sync mode' \
    'USB cable: Connect; entering MTP sync mode' \
    'the guest did not show Charge or Connect; entering MTP sync mode' \
    'the cable is out; leaving MTP sync mode' \
    'if usb_pref_is_mtp; then continue; fi' \
    'podium-usb mtp-sync on' \
    'podium-usb mtp-sync off'; do
    grep -qF -- "$pat" "$usbd" || fail "podium-usbd is missing: $pat"
done
# The guest still keeps running and gets a charge-only port on Charge.
grep -q 'podium-usb charge on' "$usbd" || fail "Charge does not make the port charge-only"
grep -q 'guest_charge_only=1' "$usbd" || fail "Charge is not remembered"
grep -q 'Charge from the guest; the guest keeps running' "$usbd" ||
    fail "Charge branch is missing"
grep -q 'the selector keeps the port charge-only' "$usbd" ||
    fail "selector Charge does not make the port charge-only"

# The bridge must never take the controller in MTP mode, and Alternative must
# still refuse it.
grep -m1 '^usb_pref_is_mtp()' "$usbd" > "$tmp/pref-helpers.sh"
awk '/^want_guest_bridge\(\)/,/^}/' "$usbd" >> "$tmp/pref-helpers.sh"
[ -s "$tmp/pref-helpers.sh" ] || fail "cannot extract the bridge helpers"
USB_MTP="$tmp/mtp"
LINUX_DISK="$tmp/linux"
NETWORK="$tmp/network"
usb_network() { [ -e "$NETWORK" ]; }
# shellcheck disable=SC1090
. "$tmp/pref-helpers.sh"
rm -f "$tmp/mtp" "$tmp/linux" "$tmp/network"
want_guest_bridge || fail "Default mode must offer the guest bridge"
: > "$LINUX_DISK"
want_guest_bridge && fail "Alternative mode must not offer the guest bridge"
rm -f "$LINUX_DISK"
: > "$USB_MTP"
want_guest_bridge && fail "MTP mode must not offer the guest bridge"
usb_pref_is_mtp || fail "usb_pref_is_mtp did not see the MTP marker"
rm -f "$USB_MTP"

# ---- podium-usb mtp-sync on/off against a fixture gadget --------------------
mkdir -p "$tmp/gadget/configs/c.1" "$tmp/gadget/functions/ffs.mtp" "$tmp/gadget/strings"
mkdir -p "$tmp/share/Music" "$tmp/views/Albums/My Album"
: > "$tmp/share/Music/a.mp3"
ln -s "$tmp/share/Music/a.mp3" "$tmp/views/Albums/My Album/01 Song.mp3"
cat > "$tmp/umtprd" <<'SH'
#!/bin/sh
# Fixture responder: the platform umtprd's -cmd mount/unmount interface.
case "${1:-}" in
-conf) exit 0 ;;
-cmd:mount:*) printf '{"schema":1,"pid":1,"roots":["%s"]}\n' "$FAKE_MTP_SHARE" > "$FAKE_MTP_ROOTS" ;;
-cmd:unmount:*) printf '{"schema":1,"pid":1,"roots":[]}\n' > "$FAKE_MTP_ROOTS" ;;
-cmd:*) exit 0 ;;
esac
exit 0
SH
chmod 755 "$tmp/umtprd"
: > "$tmp/umtprd.conf"
printf '{"schema":1,"pid":1,"roots":[]}\n' > "$tmp/roots.json"
cat > "$tmp/S90conduit" <<'SH'
#!/bin/sh
echo "$1" >> "$S90_LOG"
exit 0
SH
chmod 755 "$tmp/S90conduit"
cat > "$tmp/iridium-vpod" <<'SH'
#!/bin/sh
echo "$1" >> "$VPOD_CALLS"
[ "$1" = "label" ] && echo "RYAN'S Y2"
exit 0
SH
chmod 755 "$tmp/iridium-vpod"
cat > "$tmp/port" <<'SH'
#!/bin/sh
echo "$*" >> "$PORT_LOG"
exit 0
SH
chmod 755 "$tmp/port"
cat > "$tmp/podium-flags" <<'SH'
#!/bin/sh
echo "$1" >> "$FLAGS_LOG"
exit 0
SH
chmod 755 "$tmp/podium-flags"

export PODIUM_GADGET_DIR="$tmp/gadget"
export PODIUM_USB_DRYRUN=1
export PODIUM_USB_STORAGE_FILE="$tmp/usb-storage"
export PODIUM_USB_STATE_FILE="$tmp/disk-state"
export PODIUM_USB_MTP_SYNC_FILE="$tmp/mtp-sync"
export PODIUM_INIT_SCRIPT="$tmp/S90conduit"
export S90_LOG="$tmp/s90.log"
export PODIUM_VPOD_BIN="$tmp/iridium-vpod"
export VPOD_CALLS="$tmp/vpod-calls.log"
export PODIUM_VPOD_SHARE="$tmp/share"
export PODIUM_LIBRARY_VIEWS="$tmp/views"
export PODIUM_FLAGS_BIN="$tmp/podium-flags"
export FLAGS_LOG="$tmp/flags.log"
export PODIUM_VPOD_LOG="$tmp/vpod.log"
export PODIUM_CHARGE_FILE="$tmp/charge"
export PODIUM_BRIDGE_FILE="$tmp/bridge"
export PODIUM_GUEST_FILE="$tmp/guest"
export PODIUM_DISK_MODE_FILE="$tmp/disk-mode"
export PODIUM_PORT_BIN="$tmp/port"
export PORT_LOG="$tmp/port.log"
export PODIUM_LINKS_FILE="$tmp/links"
export PODIUM_MSC_STATE="$tmp/msc"
export PODIUM_FFS_MNT="$tmp/ffs-ipod"
export PODIUM_SD_MNT="$tmp/sd"
export PODIUM_MSC_BIN="$tmp/no-msc"
export PODIUM_USB_MTP_MOUNTED="$tmp/mtp-mounted"
export PODIUM_UMTPRD="$tmp/umtprd"
export PODIUM_UMTPRD_CONF="$tmp/umtprd.conf"
export PODIUM_MTP_CONF="$tmp/umtprd-vpod.conf"
export PODIUM_MTP_LABEL_FILE="$tmp/mtp-label"
export PODIUM_MTP_UMTPRD_PID="$tmp/mtp-umtprd.pid"
export PODIUM_MTP_LOG="$tmp/mtp-umtprd.log"
export PODIUM_MTP_ROOTS="$tmp/roots.json"
export PODIUM_MTP_LIBRARY_BIN="$poc/podium-mtp-library"
export PODIUM_LIBRARY_BIN="$tmp/no-library"
export FAKE_MTP_ROOTS="$tmp/roots.json"
export FAKE_MTP_SHARE="$tmp/share"

: > "$tmp/charge"
sh "$usb" mtp-sync on > "$tmp/on.out" 2>&1 || { cat "$tmp/on.out" >&2; fail "mtp-sync on failed"; }
[ ! -e "$tmp/charge" ] || fail "mtp-sync on kept the charge-only marker"
[ -e "$tmp/usb-storage" ] || fail "mtp-sync on did not opt storage in"
[ -L "$tmp/gadget/configs/c.1/ffs.mtp" ] || fail "mtp-sync on did not link ffs.mtp"
grep -qx stop "$tmp/s90.log" || fail "mtp-sync on did not stop the selector/guest"
grep -qx share "$VPOD_CALLS" || fail "mtp-sync on did not share the vPod volume"
[ -d "$tmp/share/Library" ] || fail "mtp-sync on did not create the Library view"
[ "$(cat "$tmp/share/Library/Albums/My Album/Play.m3u8" 2>/dev/null)" = "../../../Music/a.mp3" ] ||
    fail "the Library playlist does not hold a relative track path"
[ -e "$tmp/mtp-sync" ] || fail "mtp-sync on did not write its active marker"
[ "$(sh "$usb" mtp-sync status)" = active ] || fail "status is not active after on"
grep -q 'MTP sync mode is on the port' "$tmp/on.out" || fail "on did not say it is on"
grep -qF "MTP sync mode is on the port (RYAN'S Y2 = vPod volume)" "$tmp/on.out" ||
    fail "on did not name the vPod storage with its volume label"
grep -qF "storage \"$tmp/share\" \"RYAN'S Y2\" \"rw,notmounted\"" "$tmp/umtprd-vpod.conf" ||
    fail "the MTP responder config does not name the single vPod storage with the volume label"
grep -q '^storage ' "$tmp/umtprd-vpod.conf" || fail "the MTP responder config has no storage"
[ "$(grep -c '^storage ' "$tmp/umtprd-vpod.conf")" = 1 ] ||
    fail "the MTP responder config kept extra platform storages"
grep -qF 'IRIDIUM_VPOD_NOFLUSH=1 "$VPOD_BIN" share' "$usb" ||
    fail "mtp-sync on does not mount the MTP share without per-close flush"
grep -q 'upload_gen=' "$usbd" || fail "the daemon upload generation still overwrites gen"
grep -qF 'IRIDIUM_VPOD_REFRESH_VIEWS=1 "$VPOD_BIN" sync' "$usb" ||
    fail "mtp-sync on does not refresh views before building Library"
grep -q -- '--refresh-views' "$poc/iridium-vpod" ||
    fail "iridium-vpod sync cannot ask podium-library to refresh views"
grep -q 'clear_dir(dir)' "$poc/podium-library.c" ||
    fail "a view rebuild keeps stale or duplicate links"
grep -q 'Wait for connection' "$usb" ||
    fail "mtp-sync on binds before the responder wrote its descriptors"

sh "$usb" mtp-sync off > "$tmp/off.out" 2>&1 || { cat "$tmp/off.out" >&2; fail "mtp-sync off failed"; }
[ ! -e "$tmp/usb-storage" ] || fail "mtp-sync off did not remove the storage opt-in"
[ ! -e "$tmp/mtp-sync" ] || fail "mtp-sync off did not clear the active marker"
[ ! -e "$tmp/gadget/configs/c.1/ffs.mtp" ] || fail "mtp-sync off did not unlink ffs.mtp"
grep -qx sync "$VPOD_CALLS" || fail "mtp-sync off did not run the library sync"
grep -qx unshare "$VPOD_CALLS" || fail "mtp-sync off did not release the MTP share"
[ ! -e "$tmp/share/Library" ] || fail "mtp-sync off left the Library view on the volume"
grep -qx start "$tmp/s90.log" || fail "mtp-sync off did not restart the selector"
grep -qx import-disk "$FLAGS_LOG" || fail "mtp-sync off did not import disk flags"
[ "$(sh "$usb" mtp-sync status)" = inactive ] || fail "status is not inactive after off"

# ---- library views and guest/desktop rows -----------------------------------
grep -q 'Album Artists/%s/%s' "$poc/podium-library.c" || fail "Album Artists view is missing"
grep -q 'Albums/%s' "$poc/podium-library.c" || fail "Albums view is missing"
grep -q 't->album_artist\[0\]' "$poc/podium-library.c" || fail "album artist tags are not read"
grep -q 'Add-to-iPod' "$poc/iridium-vpod" || fail "root drop ingest is missing"
grep -qF '"$mnt/"[.]*) continue' "$poc/iridium-vpod" ||
    fail "the root drop scan walks the hidden .iridium-originals vault"
grep -q 'Charge only, or connect this iPod' "$poc/podium-conduit.c" ||
    fail "the selector prompt has no Connect wording"
grep -q 'USB_MTP_FILE' "$poc/podium-conduit.c" || fail "the selector prompt ignores MTP mode"
grep -q 'mtp ? "usb-connect" : "usb-cable"' "$root/firmware/rvx/usb-sync-charge/main.c" ||
    fail "the guest prompt does not switch to Connect in MTP mode"
grep -q 'connect = "Connect"' "$root/firmware/rvx/usb-sync-charge/translations/en.toml" ||
    fail "the guest Connect label is missing"
grep -q 'Update iPod Library' "$poc/iridium-y2-settings.c" ||
    fail "Iridium Settings has no Update iPod Library row"
grep -q 'update_ipod_library' "$root/repriseOS-extensions/extensions/youtube-music/main.c" ||
    fail "RepriseOS Settings has no Update iPod Library row"
grep -q 'update_library_chosen' "$root/repriseOS-extensions/extensions/youtube-music/main.c" ||
    fail "RepriseOS Update iPod Library action is missing"
grep -q '"usb-prefer", "mtp"' "$poc/iridium-ctld.c" ||
    fail "Iridium USB MTP button does not select MTP mode"

echo "test-usb-mtp-sync: ok"
