#!/bin/sh
# test-usb-presentation: the port shows the system it stands in for, and
# nothing else.
#
# Why: Y2Linux's gadget carries a USB network interface (Linux's SSH) and MTP.
# Both are fine in Linux's own mode and both are wrong on the port while an
# iPod system is presented: a computer enumerates a network adapter beside the
# iPod, and MTP offers the same card through a second protocol and a second
# writer. The network used to survive on the port through a state file, which
# is exactly the host-side difference from the hardware. Disk mode is the path
# that actually runs when a guest's own USB stack does not answer, so it is the
# one tested: the function set, the USB identity the disk is presented with,
# the SCSI answer that goes with it, and the checker's ability to fail.
#
# A staged configfs tree (PODIUM_GADGET_DIR) stands in for the player, and the
# state files are redirected, so no device and no root are needed.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

gadget=$tmp/gadget
mkdir -p "$gadget/configs/c.1" "$gadget/strings/0x409" \
         "$gadget/functions/ffs.mtp" "$gadget/functions/ecm.usb0"
echo 0x0525 > "$gadget/idVendor"
echo 0xa4aa > "$gadget/idProduct"
echo 0x0100 > "$gadget/bcdDevice"
echo Y2Linux > "$gadget/strings/0x409/manufacturer"
echo Y2 > "$gadget/strings/0x409/product"
echo Y2LINUX-DEV-01 > "$gadget/strings/0x409/serialnumber"
echo fe800000.usb > "$gadget/UDC"
ln -s "$gadget/functions/ecm.usb0" "$gadget/configs/c.1/ecm.usb0"
ln -s "$gadget/functions/ffs.mtp" "$gadget/configs/c.1/ffs.mtp"

# A disk the export can attach (any file: the kernel path only records it).
image=$tmp/disk.img
truncate -s 4096K "$image"

# pidof is the runtime probe `check` uses; a shim lets the test say whether a
# guest is running without one.
mkdir -p "$tmp/bin"
cat > "$tmp/bin/pidof" <<'EOF'
#!/bin/sh
case "${1:-}" in
runner-y2) [ -f "$PODIUM_TEST_GUEST" ] && { echo 4242; exit 0; }; exit 1;;
*) exit 1;;
esac
EOF
chmod +x "$tmp/bin/pidof"
PATH=$tmp/bin:$PATH

export PODIUM_GADGET_DIR=$gadget \
       PODIUM_LINKS_FILE=$tmp/links \
       PODIUM_STATE_FILE=$tmp/state \
       PODIUM_DISK_MODE_FILE=$tmp/disk-mode \
       PODIUM_GUEST_FILE=$tmp/guest \
       PODIUM_SAVED_ID_FILE=$tmp/own-id \
       PODIUM_FIREWIRE_GUID_FILE=$tmp/guid \
       PODIUM_IDENTITY_FILE=$tmp/identity \
       PODIUM_CHARGE_FILE=$tmp/charge \
       PODIUM_CHECKPOINT_FILE=$tmp/checkpoint.xml \
       PODIUM_TEST_GUEST=$tmp/guest-running
tool=$here/../podium-usb

# The functions linked into the configuration, sorted for comparison.
funcs() {
    for link in "$gadget/configs/c.1"/*; do
        [ -L "$link" ] && basename "$link"
    done | sort | tr '\n' ' '
}

# Linux's own mode: the platform's device, not judged as an iPod.
"$tool" check > /dev/null || fail "check failed in Linux's own mode"

# A Rockbox build's disk: Rockbox's own mass-storage presentation, with the
# network and MTP gone even though the gadget had both.
rm -rf "$gadget/functions/mass_storage.vpod"
"$tool" disk on "$image" rockbox > "$tmp/rockbox.txt" 2>&1 || fail "disk on rockbox failed"
[ "$(funcs)" = "mass_storage.vpod " ] || fail "the Rockbox port carries $(funcs)"
[ "$(cat "$gadget/idVendor")" = "0x05ac" ] || fail "Rockbox did not get Apple's vendor id"
[ "$(cat "$gadget/idProduct")" = "0x1209" ] || fail "Rockbox did not get its own product id"
[ "$(cat "$gadget/strings/0x409/product")" = "Rockbox media player" ] ||
    fail "the product string is not Rockbox's"
[ "$(cat "$gadget/bcdDevice")" = "0x0001" ] || fail "bcdDevice kept another presentation's value"
[ "$(cat "$tmp/disk-mode")" = "rockbox" ] || fail "the disk's mode was not recorded"
# The SCSI answer travels with the identity: ask the dry run what the
# userspace disk would announce (the kernel path records it in the LUN
# instead, which a host with the kernel function sees as its own INQUIRY).
[ "$(cat "$gadget/functions/mass_storage.vpod/lun.0/inquiry_string" 2>/dev/null)" = \
  "$(printf '%-8s%-16s%-4s' Rockbox 'media player' 1.00)" ] ||
    fail "the Rockbox disk's INQUIRY answer is missing or wrong"
PODIUM_USB_DRYRUN=1 "$tool" disk on "$image" rockbox > "$tmp/rockbox-dry.txt" 2>&1 ||
    fail "the dry run failed for Rockbox"
grep -q -- "--vendor Rockbox" "$tmp/rockbox-dry.txt" || fail "the SCSI answer is not Rockbox's"
grep -q -- "--rev 1.00" "$tmp/rockbox-dry.txt" || fail "the Rockbox revision is not 1.00"
grep -q -- "--serial $(cat "$tmp/guid")" "$tmp/rockbox-dry.txt" ||
    fail "the Rockbox serial is not the FireWire GUID"
! grep -q -- "--checkpoint" "$tmp/rockbox-dry.txt" ||
    fail "a Rockbox disk carries an Apple checkpoint record"
"$tool" check > /dev/null || fail "check failed on a clean Rockbox disk"
"$tool" view | grep -q "Rockbox media player" || fail "view does not report the identity"

# A stale link record (a crash between recording and removing) must not let a
# function the platform re-linked survive on an iPod's port.
: > "$tmp/links"
ln -sfn "$gadget/functions/ecm.usb0" "$gadget/configs/c.1/ecm.usb0"
if "$tool" check > "$tmp/check-stale.txt" 2>&1; then fail "check passed with ecm on a Rockbox disk"; fi
grep -q "ecm.usb0" "$tmp/check-stale.txt" || fail "check did not name the extra function"
"$tool" disk off > /dev/null 2>&1 || fail "disk off failed"
rm -rf "$gadget/functions/mass_storage.vpod"
"$tool" disk on "$image" rockbox > /dev/null 2>&1 || fail "the second disk on failed"
[ "$(funcs)" = "mass_storage.vpod " ] || fail "a re-linked network function survived: $(funcs)"

# The retail software's disk: Apple's ids, the iPod string and INQUIRY.
"$tool" disk off > /dev/null 2>&1 || fail "disk off failed"
rm -rf "$gadget/functions/mass_storage.vpod"
"$tool" disk on "$image" ipod > "$tmp/ipod.txt" 2>&1 || fail "disk on ipod failed"
[ "$(funcs)" = "mass_storage.vpod " ] || fail "the iPod port carries $(funcs)"
[ "$(cat "$gadget/idVendor")" = "0x05ac" ] || fail "the iPod disk did not get Apple's id"
[ "$(cat "$gadget/strings/0x409/product")" = "iPod" ] || fail "the product string is not iPod"
[ "$(cat "$gadget/functions/mass_storage.vpod/lun.0/inquiry_string" 2>/dev/null)" = "Apple   iPod            1.62" ] ||
    fail "the iPod disk's INQUIRY answer is missing or wrong"
PODIUM_USB_DRYRUN=1 "$tool" disk on "$image" ipod > "$tmp/ipod-dry.txt" 2>&1 ||
    fail "the dry run failed for the iPod"
grep -q -- "--vendor Apple" "$tmp/ipod-dry.txt" || fail "the SCSI answer is not Apple's"
grep -q -- "--checkpoint $tmp/checkpoint.xml" "$tmp/ipod-dry.txt" ||
    fail "the retail disk has no checkpoint record"
[ -s "$tmp/checkpoint.xml" ] || fail "the checkpoint plist was not written"
"$tool" check > /dev/null || fail "check failed on a clean iPod disk"

# The identity profile decides the USB ids and the SCSI answer, and check must
# load it: a Classic disk is 0x1261, not this script's default 0x1209. Both the
# Video and the Classic answer INQUIRY revision 1.62 (the field does not carry
# the firmware version), so the profile is visible in the ids, not the string.
echo classic7 > "$tmp/identity"
"$tool" disk off > /dev/null 2>&1 || fail "disk off failed before the Classic export"
"$tool" disk on "$image" ipod > /dev/null 2>&1 || fail "the Classic export failed"
[ "$(cat "$gadget/functions/mass_storage.vpod/lun.0/inquiry_string" 2>/dev/null)" = \
  "Apple   iPod            1.62" ] || fail "the Classic disk's INQUIRY answer is not 1.62"
[ "$(cat "$gadget/idProduct")" = "0x1261" ] || fail "the Classic disk did not get its product id"
"$tool" check > "$tmp/check-classic.txt" 2>&1 ||
    fail "check rejected a correct Classic export: $(cat "$tmp/check-classic.txt")"
"$tool" view | grep -q "0x05ac:0x1261" || fail "view does not report the Classic ids"
rm -f "$tmp/identity"

# A plain disk (the desktop's, an idle one) is Linux's: no identity is claimed
# and `check` does not pretend it is an iPod.
"$tool" disk off > /dev/null 2>&1 || fail "disk off failed"
"$tool" disk on "$image" > /dev/null 2>&1 || fail "plain disk on failed"
[ "$(cat "$gadget/idVendor")" = "0x0525" ] || fail "the plain disk claimed another vendor"
PODIUM_USB_DRYRUN=1 "$tool" disk on "$image" > "$tmp/plain-dry.txt" 2>&1 || fail "the plain dry run failed"
grep -q -- "--vendor Linux" "$tmp/plain-dry.txt" || fail "a plain disk is announced as an iPod"
"$tool" check > /dev/null || fail "check failed on a plain disk"

# check() must fail when the record says a disk is exported but the controller
# is unbound, and when a guest marker coexists with a bound platform gadget.
: > "$gadget/UDC"
if "$tool" check > "$tmp/check-unbound.txt" 2>&1; then fail "check passed with a recorded disk that is not bound"; fi
grep -q "not bound" "$tmp/check-unbound.txt" || fail "check did not explain the unbound disk"
echo dummy > "$gadget/UDC"
"$tool" check > /dev/null || fail "check failed again on a bound plain disk"
"$tool" disk off > /dev/null 2>&1 || fail "the last disk off failed"
# With no disk recorded, the guest marker is the owner: a bound platform
# gadget beside it is the forbidden state.
echo rockbox > "$tmp/guest"
if "$tool" check > "$tmp/check-guest-bound.txt" 2>&1; then fail "check passed with a guest marker and a bound gadget"; fi
grep -q "gadget is bound" "$tmp/check-guest-bound.txt" || fail "check did not explain the guest/bound conflict"
rm -f "$tmp/guest"
[ "$(funcs)" = "ecm.usb0 ffs.mtp " ] || fail "Linux's functions did not come back: $(funcs)"
[ "$(cat "$gadget/idVendor")" = "0x0525" ] || fail "Linux's identity did not come back"

# A bound platform gadget while a guest runs is the forbidden difference: the
# checker has to say so, and has to pass once the gadget is unbound.
: > "$tmp/guest-running"
echo dummy > "$gadget/UDC"
if "$tool" check > "$tmp/check-guest.txt" 2>&1; then fail "check passed with Linux's gadget bound during a guest"; fi
grep -q "while a guest runs" "$tmp/check-guest.txt" || fail "check did not explain the bound gadget"
: > "$gadget/UDC"
"$tool" check > /dev/null || fail "check failed with the guest's own USB in charge"
rm -f "$tmp/guest-running"

# A refused export must put Linux's own device back: a functionless port with
# the front end stopped is worse than the error itself.
cat > "$tmp/fail-msc" <<'EOF'
#!/bin/sh
exit 1
EOF
chmod +x "$tmp/fail-msc"
if PODIUM_MSC_BIN="$tmp/fail-msc" "$tool" disk on "$image" rockbox > "$tmp/fail.txt" 2>&1; then
    fail "a failing export reported success"
fi
[ "$(funcs)" = "ecm.usb0 ffs.mtp " ] || fail "a failed export left the port with $(funcs)"
[ ! -f "$tmp/state" ] || fail "a failed export recorded a disk that is not there"

# A stale bridge marker does not make a bound Linux gadget acceptable.
: > "$tmp/bridge"
ln -sfn "$gadget/functions/ecm.usb0" "$gadget/configs/c.1/ecm.usb0"
echo dummy > "$gadget/UDC"
if PODIUM_BRIDGE_FILE="$tmp/bridge" "$tool" check > "$tmp/check-bridge.txt" 2>&1; then
    fail "check passed with a bridge marker and a bound gadget"
fi
rm -f "$tmp/bridge" "$gadget/configs/c.1/ecm.usb0"
: > "$gadget/UDC"

# Charge-only presents no function at all, so a charger cannot enumerate.
"$tool" charge on > /dev/null 2>&1 || fail "charge on failed"
[ -z "$(cat "$gadget/UDC")" ] || fail "charge-only left the gadget bound"

echo "test-usb-presentation: ok"
