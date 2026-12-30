#!/bin/sh
# Self-test for the Y2Reborn / Y2Linux Beta 10 App SDK package.
# Validates manifests, USB passthrough hook, Quick Menu triggers, capability
# gating, and launcher defaults without root or player hardware.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

sh -n "$here/vpod-y2reborn-usb-hook"
sh -n "$here/vpod-y2reborn-launch"

# 1. Validate all three manifests with Python stdlib json.
python3 - "$here" <<'PY'
import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
for name in ("vpod.application.json", "iridium.app.json", "reprise.app.json"):
    d = json.loads((root / name).read_text())
    assert d["schema"] == "org.y2reborn.app/v0", name
    assert d["id"] == "org.vpod.classic", name
    assert d["engine"]["default"] == "performance", name
    assert "accurate" in d["engine"]["modes"], name
    assert d["usb"]["mode"] == "passthrough", name
    assert d["usb"]["preserve_disk_passthrough"] is True, name
    assert "menu+select" in d["quick_menu"]["combos"], name
    assert d["quick_menu"]["power_hold_ms"] == 3000, name
    assert d["quick_menu"]["reborn_power_menu_preserved"] is True, name
    assert "fm_radio" in d["capabilities"]["optional"], name
    assert "usb_passthrough" in d["capabilities"]["optional"], name
    if name == "reprise.app.json":
        assert d["guest_api"]["reprise_extension_api"] == "2.21"
print("PASS: manifests valid")
PY

# 2. Validate USB passthrough hook (missing vs present raw-gadget).
raw="$tmp/raw-gadget"
req="$tmp/usb-bridge"
if PODIUM_RAW_GADGET_NODE="$raw" PODIUM_RAW_GADGET_KO="$tmp/none.ko" \
   PODIUM_PORT_TOOL="$tmp/none" PODIUM_BRIDGE_REQUEST="$req" \
   "$here/vpod-y2reborn-usb-hook" check >/dev/null 2>&1; then
    fail "usb-hook check should fail without raw-gadget/podium-port"
fi
: > "$raw"
PODIUM_RAW_GADGET_NODE="$raw" PODIUM_BRIDGE_REQUEST="$req" \
    "$here/vpod-y2reborn-usb-hook" passthrough >/dev/null
[ -e "$req" ] || fail "usb-hook passthrough did not create bridge request"
PODIUM_RAW_GADGET_NODE="$raw" PODIUM_BRIDGE_REQUEST="$req" \
    "$here/vpod-y2reborn-usb-hook" status | grep -q 'mode=passthrough.*available=1.*requested=1' ||
    fail "usb-hook status mismatch"
PODIUM_RAW_GADGET_NODE="$raw" PODIUM_BRIDGE_REQUEST="$req" \
    "$here/vpod-y2reborn-usb-hook" release >/dev/null
[ ! -e "$req" ] || fail "usb-hook release did not remove bridge request"
echo "PASS: usb passthrough hook"

# 3. Validate launcher defaults & capability gating.
out_ir=$(VPOD_STATE_DIR="$tmp/state" PODIUM_FM_SYSFS="$tmp/no-fm" \
    PODIUM_RAW_GADGET_NODE="$raw" "$here/vpod-y2reborn-launch" --sdk iridium --print-env)
echo "$out_ir" | grep -qx 'VPOD_SDK=iridium' || fail "missing VPOD_SDK=iridium"
echo "$out_ir" | grep -qx 'VPOD_EMU_MODE=performance' || fail "default mode != performance"
echo "$out_ir" | grep -qx 'VPOD_QUICK_MENU_COMBO=menu+select' || fail "missing menu+select"
echo "$out_ir" | grep -qx 'VPOD_POWER_QM_HOLD_MS=3000' || fail "missing 3000 ms hold"
echo "$out_ir" | grep -qx 'VPOD_USB_MODE=passthrough' || fail "missing usb passthrough mode"
echo "$out_ir" | grep -qx 'VPOD_CAP_FM=0' || fail "FM should be 0 when sysfs absent"
echo "$out_ir" | grep -qx 'VPOD_CAP_USB_PASSTHROUGH=1' || fail "USB passthrough cap should be 1"

mkdir -p "$tmp/fm-ok"
out_rp=$(VPOD_STATE_DIR="$tmp/state" PODIUM_FM_SYSFS="$tmp/fm-ok" \
    PODIUM_RAW_GADGET_NODE="$tmp/no-raw" PODIUM_RAW_GADGET_KO="$tmp/no.ko" \
    PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk reprise --mode accurate --print-env)
echo "$out_rp" | grep -qx 'VPOD_SDK=reprise' || fail "missing VPOD_SDK=reprise"
echo "$out_rp" | grep -qx 'VPOD_EMU_MODE=accurate' || fail "accurate mode override failed"
echo "$out_rp" | grep -qx 'VPOD_CAP_FM=1' || fail "FM should be 1 when sysfs present"
echo "$out_rp" | grep -qx 'VPOD_CAP_USB_PASSTHROUGH=0' || fail "USB passthrough cap should be 0"
echo "PASS: launcher env & capability gating"

echo "test-y2reborn-sdk: ok"
