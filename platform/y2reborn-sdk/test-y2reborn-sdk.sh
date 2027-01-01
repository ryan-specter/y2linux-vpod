#!/bin/sh
# Self-test for the Y2Reborn / Y2Linux Beta 10 App SDK package.
# Validates manifests, USB passthrough hook (podium-port + UDC handoff),
# Quick Menu chord consistency, capability gating, .vpod-store contract
# (sd-root -> the card itself as drive, metadata in <sd>/.vpod-store and a
# vpod-owned marker, legacy .vpod-store/drive support, unowned/symlink
# refusal, folder fallback, 3-arg podium-library import), and exact argv/env
# delivered to the runner.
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
    assert "menu+play_pause" in d["quick_menu"]["combos"], name
    assert "menu+select" not in d["quick_menu"]["combos"], name
    assert d["quick_menu"]["power_hold_ms"] == 3000, name
    assert d["quick_menu"]["reborn_power_menu_preserved"] is True, name
    assert "fm_radio" in d["capabilities"]["optional"], name
    assert "usb_passthrough" in d["capabilities"]["optional"], name
    assert d["data"]["drive_scope_default"] == "sd_root", name
    assert d["data"]["drive_scopes"] == ["sd_root", "sd_folder", "folder", "image"], name
    assert d["data"]["drive_location_env"] == "VPOD_DRIVE_LOCATION", name
    assert d["data"]["onboarding"]["ask_on_first_run"] is True, name
    assert d["data"]["onboarding"]["storage_choices"] == ["sd_root", "sd_folder", "folder"], name
    assert d["data"]["onboarding"]["fresh_start_ask"] is True, name
    assert d["data"]["non_destructive_host_files"] is True, name
    assert d["data"]["drag_drop_library_import"] is True, name
    if name == "reprise.app.json":
        assert d["guest_api"]["reprise_extension_api"] == "2.21"
    # Reborn's own panel UI, input bridge and Get More bridge ship in the package.
    assert d["panel"] == "/usr/bin/vpod-y2reborn-panel", name
    assert d["input"] == "/usr/bin/vpod-y2reborn-input", name
    assert d["install_ctl"] == "/usr/bin/vpod-y2reborn-install-ctl", name
    assert (root / d["icon"]).is_file(), name
    assert d["art"]["panel"] == [480, 360], name
    # No touch UI on the Y2: the physical wheel is the only input.
    assert "touch" not in d["inputs"], name
    assert "touch" not in d["capabilities"]["optional"], name
    assert d["play"]["no_gui_boot"] is True and d["play"]["exit_to_menu"] is True, name
    assert d["play"]["usb_debug_default_on"] is True, name
    assert d["gaming_extras"]["default_in_play"] is True, name
    assert d["gaming_extras"]["default_regular"] is False, name
print("PASS: manifests valid")
PY

# 2. Validate USB passthrough hook (unavailable vs mock podium-port + UDC handoff).
raw="$tmp/raw-gadget"
req="$tmp/usb-bridge"
udc_file="$tmp/podium-usb.udc"
gadget="$tmp/gadget"
port_log="$tmp/port.log"
port_mock="$tmp/podium-port"
mkdir -p "$gadget"
printf 'musb-hdrc.0.auto\n' > "$gadget/UDC"

cat > "$port_mock" <<EOF
#!/bin/sh
echo "\$*" >> "$port_log"
case "\${1:-}" in
status) echo "free" ;;
check) exit 0 ;;
claim|release|linux-pause|linux-resume) exit 0 ;;
*) exit 4 ;;
esac
EOF
chmod +x "$port_mock"

# Missing raw-gadget (even with podium-port) must fail.
if PODIUM_RAW_GADGET_NODE="$raw" PODIUM_RAW_GADGET_KO="$tmp/none.ko" \
   PODIUM_PORT_TOOL="$port_mock" PODIUM_BRIDGE_REQUEST="$req" \
   "$here/vpod-y2reborn-usb-hook" check >/dev/null 2>&1; then
    fail "usb-hook check should fail without raw-gadget"
fi
if PODIUM_RAW_GADGET_NODE="$raw" PODIUM_RAW_GADGET_KO="$tmp/none.ko" \
   PODIUM_PORT_TOOL="$port_mock" PODIUM_BRIDGE_REQUEST="$req" \
   "$here/vpod-y2reborn-usb-hook" passthrough 1234 >/dev/null 2>&1; then
    fail "usb-hook passthrough should fail without raw-gadget"
fi

# Missing podium-port (even with raw-gadget) must fail.
: > "$raw"
if PODIUM_RAW_GADGET_NODE="$raw" PODIUM_RAW_GADGET_KO="$tmp/none.ko" \
   PODIUM_PORT_TOOL="$tmp/no-port" PODIUM_BRIDGE_REQUEST="$req" \
   "$here/vpod-y2reborn-usb-hook" check >/dev/null 2>&1; then
    fail "usb-hook check should fail without podium-port"
fi
if PODIUM_RAW_GADGET_NODE="$raw" PODIUM_RAW_GADGET_KO="$tmp/none.ko" \
   PODIUM_PORT_TOOL="$tmp/no-port" PODIUM_BRIDGE_REQUEST="$req" \
   "$here/vpod-y2reborn-usb-hook" passthrough 1234 >/dev/null 2>&1; then
    fail "usb-hook passthrough should fail without podium-port"
fi

# Full passthrough -> status -> release handoff.
: > "$port_log"
PODIUM_RAW_GADGET_NODE="$raw" PODIUM_PORT_TOOL="$port_mock" \
    PODIUM_BRIDGE_REQUEST="$req" PODIUM_GADGET_DIR="$gadget" \
    PODIUM_UDC_FILE="$udc_file" \
    "$here/vpod-y2reborn-usb-hook" passthrough 1234 >/dev/null
[ -e "$req" ] || fail "usb-hook passthrough did not create bridge request"
[ -s "$udc_file" ] && [ "$(cat "$udc_file")" = "musb-hdrc.0.auto" ] || fail "usb-hook did not save UDC"
[ -z "$(cat "$gadget/UDC")" ] || fail "usb-hook did not unbind UDC"
grep -qx 'claim guest y2reborn 1234' "$port_log" || fail "usb-hook did not claim port"
grep -qx 'linux-pause' "$port_log" || fail "usb-hook did not pause linux USB"
PODIUM_RAW_GADGET_NODE="$raw" PODIUM_PORT_TOOL="$port_mock" \
    PODIUM_BRIDGE_REQUEST="$req" \
    "$here/vpod-y2reborn-usb-hook" status | grep -q 'mode=passthrough.*available=1.*requested=1.*port_owner=free' ||
    fail "usb-hook status mismatch"
PODIUM_RAW_GADGET_NODE="$raw" PODIUM_PORT_TOOL="$port_mock" \
    PODIUM_BRIDGE_REQUEST="$req" PODIUM_GADGET_DIR="$gadget" \
    PODIUM_UDC_FILE="$udc_file" \
    "$here/vpod-y2reborn-usb-hook" release >/dev/null
[ ! -e "$req" ] || fail "usb-hook release did not remove bridge request"
[ ! -e "$udc_file" ] || fail "usb-hook release did not clear saved UDC file"
[ "$(cat "$gadget/UDC")" = "musb-hdrc.0.auto" ] || fail "usb-hook release did not restore UDC"
grep -qx 'release guest' "$port_log" || fail "usb-hook did not release port"
grep -qx 'linux-resume' "$port_log" || fail "usb-hook did not resume linux USB"
echo "PASS: usb passthrough hook"

# 3. Validate --print-env defaults and capability gating.
out_ir=$(VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$raw" \
    PODIUM_PORT_TOOL="$port_mock" \
    "$here/vpod-y2reborn-launch" --sdk iridium --print-env)
echo "$out_ir" | grep -qx 'SDK=iridium' || fail "missing SDK=iridium"
echo "$out_ir" | grep -qx 'DRIVE_SCOPE=folder' || fail "missing fallback DRIVE_SCOPE=folder"
echo "$out_ir" | grep -qx 'VPOD_EMU_MODE=performance' || fail "default mode != performance"
echo "$out_ir" | grep -qx 'VPOD_CLASSIC_RAM_MB=96' || fail "performance RAM != 96"
echo "$out_ir" | grep -qx 'AUDIO_OUT=-' || fail "default AUDIO_OUT != -"
echo "$out_ir" | grep -qx "RUNNER_TMP=$tmp/state/tmp/" || fail "RUNNER_TMP missing trailing slash"
echo "$out_ir" | grep -qx "VDISK=$tmp/state/drive" || fail "fallback VDISK not app-owned"
echo "$out_ir" | grep -qx 'PODIUM_FM_SYSFS=/nonexistent' || fail "absent FM should set PODIUM_FM_SYSFS=/nonexistent"
echo "$out_ir" | grep -qx 'QUICK_MENU_COMBO=menu+play_pause' || fail "missing menu+play_pause"
echo "$out_ir" | grep -qx 'POWER_QM_HOLD_MS=3000' || fail "missing 3000 ms hold"
echo "$out_ir" | grep -qx 'CAP_FM=0' || fail "FM should be 0 when sysfs absent"
echo "$out_ir" | grep -qx 'CAP_USB_PASSTHROUGH=1' || fail "USB passthrough cap should be 1"

mkdir -p "$tmp/sd" "$tmp/fm-ok"
printf 'unrelated host file\n' > "$tmp/sd/keep.txt"
out_sd=$(VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/sd" \
    PODIUM_FM_SYSFS="$tmp/fm-ok" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk reprise --mode accurate --print-env)
echo "$out_sd" | grep -qx 'SDK=reprise' || fail "missing SDK=reprise"
echo "$out_sd" | grep -qx 'DRIVE_SCOPE=sd_root' || fail "default with SD root != sd_root"
echo "$out_sd" | grep -qx "VDISK=$tmp/sd" || fail "sd-root VDISK must be the selected folder"
echo "$out_sd" | grep -qx "LIBRARY_MANIFEST=$tmp/sd/.vpod-store/library.manifest" || fail "sd-root manifest mismatch"
echo "$out_sd" | grep -qx 'VPOD_EMU_MODE=accurate' || fail "accurate mode override failed"
echo "$out_sd" | grep -qx 'VPOD_CLASSIC_RAM_MB=64' || fail "accurate RAM != 64"
echo "$out_sd" | grep -qx "PODIUM_FM_SYSFS=$tmp/fm-ok" || fail "present FM sysfs not preserved"
echo "$out_sd" | grep -qx 'CAP_FM=1' || fail "FM should be 1 when sysfs present"
echo "$out_sd" | grep -qx 'CAP_USB_PASSTHROUGH=0' || fail "USB passthrough cap should be 0"
echo "PASS: launcher print-env & capability gating"

# 4. Validate actual argv & env received by runner + .vpod-store + --import-media.
fake_runner="$tmp/fake-runner"
runner_out="$tmp/runner.out"
lib_log="$tmp/lib.log"
fake_lib="$tmp/podium-library"
cat > "$fake_runner" <<'EOF'
#!/bin/sh
{
    printf 'argc=%s\n' "$#"
    i=1
    for a in "$@"; do
        printf 'argv%s=%s\n' "$i" "$a"
        i=$((i + 1))
    done
    env | sort
} > "$FAKE_RUNNER_OUT"
EOF
cat > "$fake_lib" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$lib_log"
if [ "\${1:-}" = "--store" ]; then
    s="\$2/.vpod-store"
    mkdir -p "\$s"
    printf 'vpod-store 1\n' > "\$s/vpod-owned"
    printf '%s\n' "\$2"
    exit 0
fi
exit 0
EOF
chmod +x "$fake_runner" "$fake_lib"

mkdir -p "$tmp/state" "$tmp/rel"
: > "$tmp/reprise.bin"
: > "$tmp/state/Firmware-38.9.0.5"
: > "$tmp/disk.img"

# 4a. Default sd-root mode with mock podium-library --store + 3-arg --import-media.
: > "$lib_log"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" \
    VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" \
    VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/sd" \
    PODIUM_LIBRARY_TOOL="$fake_lib" \
    PODIUM_GUID=000A270012345678 \
    RUNNER_TMP="$tmp/custom-tmp" \
    PODIUM_FM_SYSFS="$tmp/no-fm" \
    PODIUM_RAW_GADGET_NODE="$raw" \
    PODIUM_PORT_TOOL="$port_mock" \
    VPOD_SDK=legacy VPOD_MODE=legacy VPOD_QUICK_MENU_COMBO=menu+select \
    VPOD_POWER_QM_HOLD_MS=1000 VPOD_REBORN_GUI_FLAG=/x \
    VPOD_USB_MODE=passthrough VPOD_CAP_FM=1 VPOD_CAP_USB_PASSTHROUGH=1 \
    "$here/vpod-y2reborn-launch" --sdk iridium --import-media "$tmp/reprise.bin"

grep -qx 'argc=1' "$runner_out" || fail "sd-root mode argc != 1"
grep -qx "argv1=$tmp/reprise.bin" "$runner_out" || fail "sd-root mode argv1 mismatch"
grep -qx "VDISK=$tmp/sd" "$runner_out" || fail "sd-root mode VDISK != selected folder"
grep -qx 'vpod-store 1' "$tmp/sd/.vpod-store/vpod-owned" || fail "missing vpod-owned marker"
grep -qx "VDISK_FIRMWARE=$tmp/state/Firmware-38.9.0.5" "$runner_out" || fail "sd-root mode VDISK_FIRMWARE mismatch"
grep -qx "RUNNER_TMP=$tmp/custom-tmp/" "$runner_out" || fail "sd-root mode RUNNER_TMP missing trailing slash"
grep -qx 'AUDIO_OUT=-' "$runner_out" || fail "sd-root mode AUDIO_OUT != -"
grep -qx 'VPOD_MACHINE=classic' "$runner_out" || fail "sd-root mode VPOD_MACHINE mismatch"
grep -qx 'VPOD_EMU_MODE=performance' "$runner_out" || fail "sd-root mode VPOD_EMU_MODE mismatch"
grep -qx 'VPOD_CLASSIC_RAM_MB=96' "$runner_out" || fail "sd-root mode VPOD_CLASSIC_RAM_MB != 96"
grep -qx 'PODIUM_FM_SYSFS=/nonexistent' "$runner_out" || fail "sd-root mode FM not gated off"
grep -qx -- "--store $tmp/sd" "$lib_log" || fail "did not call podium-library --store"
grep -qx -- "--guid 000A270012345678 $tmp/sd $tmp/sd/.vpod-store/library.manifest $tmp/sd/iPod_Control/Music" "$lib_log" || fail "--import-media did not invoke 3-arg podium-library"
[ "$(cat "$tmp/sd/keep.txt")" = "unrelated host file" ] || fail "unrelated host file was altered"
for dead in VPOD_DISK VPOD_USB_MODE VPOD_QUICK_MENU_COMBO VPOD_POWER_QM_HOLD_MS \
            VPOD_REBORN_GUI_FLAG VPOD_CAP_FM VPOD_CAP_USB_PASSTHROUGH VPOD_SDK VPOD_MODE \
            VPOD_DRIVE_SCOPE VPOD_SD_ROOT VPOD_IMPORT_ON_LAUNCH PODIUM_LIBRARY_TOOL; do
    if grep -q "^${dead}=" "$runner_out"; then
        fail "dead env var leaked to runner: $dead"
    fi
done

# 4b. Fallback claim_store refuses unowned .vpod-store and symlink .vpod-store.
mkdir -p "$tmp/bad/.vpod-store"
if env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/bad" \
    PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null 2>&1; then
    fail "must refuse unowned .vpod-store without vpod-owned marker"
fi

mkdir -p "$tmp/sym" "$tmp/target"
ln -s "$tmp/target" "$tmp/sym/.vpod-store"
if env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/sym" \
    PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null 2>&1; then
    fail "must refuse symlink .vpod-store"
fi

# 4c. Explicit --drive-scope folder overrides existing SD root (app-owned drive).
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" \
    VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" \
    VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/sd" \
    PODIUM_FM_SYSFS="$tmp/no-fm" \
    PODIUM_RAW_GADGET_NODE="$raw" \
    PODIUM_PORT_TOOL="$port_mock" \
    "$here/vpod-y2reborn-launch" --sdk iridium --drive-scope folder "$tmp/reprise.bin"

grep -qx "VDISK=$tmp/state/drive" "$runner_out" || fail "--drive-scope folder did not use app-owned drive"

# 4d. Default sd-root falls back cleanly to app-owned drive when SD root is absent.
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" \
    VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" \
    VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd" \
    PODIUM_FM_SYSFS="$tmp/no-fm" \
    PODIUM_RAW_GADGET_NODE="$raw" \
    PODIUM_PORT_TOOL="$port_mock" \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin"

grep -qx "VDISK=$tmp/state/drive" "$runner_out" || fail "absent SD root did not fall back to app-owned drive"

# 4e. Explicit VPOD_DISK image mode (wired to argv[2] + DISK_WRITE=1, VDISK unset).
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" \
    VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" \
    VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_DISK="$tmp/disk.img" \
    VDISK="$tmp/should-be-unset" \
    VDISK_FIRMWARE="$tmp/should-be-unset-fw" \
    PODIUM_FM_SYSFS="$tmp/fm-ok" \
    PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" \
    PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk reprise --mode accurate "$tmp/reprise.bin"

grep -qx 'argc=2' "$runner_out" || fail "image mode argc != 2"
grep -qx "argv1=$tmp/reprise.bin" "$runner_out" || fail "image mode argv1 mismatch"
grep -qx "argv2=$tmp/disk.img" "$runner_out" || fail "image mode argv2 mismatch"
grep -qx 'DISK_WRITE=1' "$runner_out" || fail "image mode DISK_WRITE != 1"
grep -qx 'VPOD_EMU_MODE=accurate' "$runner_out" || fail "image mode VPOD_EMU_MODE mismatch"
grep -qx 'VPOD_CLASSIC_RAM_MB=64' "$runner_out" || fail "image mode VPOD_CLASSIC_RAM_MB != 64"
grep -qx 'AUDIO_OUT=-' "$runner_out" || fail "image mode AUDIO_OUT != -"
grep -qx "PODIUM_FM_SYSFS=$tmp/fm-ok" "$runner_out" || fail "image mode FM sysfs mismatch"
for gone in VDISK VDISK_FIRMWARE VPOD_DISK; do
    if grep -q "^${gone}=" "$runner_out"; then
        fail "var should be unset in image mode: $gone"
    fi
done
echo "PASS: fake-runner argv, env, .vpod-store & 3-arg import-media"

# 5. --drive-location: a folder the user picked on the card. The store goes
#    inside it, unrelated files stay untouched, and an unowned .vpod-store
#    there is refused without erasing anything.
mkdir -p "$tmp/sd/Music" "$tmp/sd/Docs"
printf 'user document\n' > "$tmp/sd/Docs/note.txt"
printf 'ID3 track\n' > "$tmp/sd/Music/track.mp3"

: > "$runner_out"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/sd" PODIUM_LIBRARY_TOOL="$fake_lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk iridium \
    --drive-location "$tmp/sd/Music" "$tmp/reprise.bin" >/dev/null

grep -qx "VDISK=$tmp/sd/Music" "$runner_out" ||
    fail "folder-on-card VDISK must be the selected folder"
grep -qx 'vpod-store 1' "$tmp/sd/Music/.vpod-store/vpod-owned" ||
    fail "folder-on-card claim did not write the vpod-owned marker"
[ "$(cat "$tmp/sd/Docs/note.txt")" = "user document" ] || fail "user document altered"
[ "$(cat "$tmp/sd/Music/track.mp3")" = "ID3 track" ] || fail "media next to the store altered"

# The same folder under the card reports sd_folder; a folder outside the
# card reports custom_folder. (Both locations must exist; --print-env
# resolves exactly what a real launch would.)
mkdir -p "$tmp/elsewhere"
VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" VPOD_SD_ROOT="$tmp/sd" \
    PODIUM_FM_SYSFS="$tmp/no-fm" \
    "$here/vpod-y2reborn-launch" --sdk iridium --print-env \
    --drive-location "$tmp/elsewhere" | grep -qx 'DRIVE_SCOPE=custom_folder' ||
    fail "custom location scope mismatch"

# The same folder under the card reports sd_folder.
VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" VPOD_SD_ROOT="$tmp/sd" \
    PODIUM_FM_SYSFS="$tmp/no-fm" \
    "$here/vpod-y2reborn-launch" --sdk iridium --print-env \
    --drive-location "$tmp/sd/Music" | grep -qx 'DRIVE_SCOPE=sd_folder' ||
    fail "folder-on-card scope mismatch"

# sd-folder without a location is a usage error.
if "$here/vpod-y2reborn-launch" --drive-scope sd-folder --print-env >/dev/null 2>&1; then
    fail "sd-folder without --drive-location must fail"
fi

# An unowned .vpod-store inside the picked folder is refused, untouched.
mkdir -p "$tmp/sd/Bad/.vpod-store"
printf 'not vpods\n' > "$tmp/sd/Bad/.vpod-store/secret"
if env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/sd" \
    PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    "$here/vpod-y2reborn-launch" --sdk iridium \
    --drive-location "$tmp/sd/Bad" "$tmp/reprise.bin" >/dev/null 2>&1; then
    fail "must refuse an unowned .vpod-store in a picked folder"
fi
[ "$(cat "$tmp/sd/Bad/.vpod-store/secret")" = "not vpods" ] ||
    fail "refused store contents altered"
[ ! -e "$tmp/sd/Bad/.vpod-store/vpod-owned" ] || fail "marker written into a refused store"
echo "PASS: --drive-location (folder on the card), preservation & refusal"

# 6. --onboard: choice 2 = a folder on the card; the choice is saved and the
#    next ordinary launch uses it with no question.
: > "$runner_out"
rm -f "$tmp/state/storage.choice"
printf '2\n%s/Music\n' "$tmp/sd" | env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/sd" PODIUM_LIBRARY_TOOL="$fake_lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    VPOD_ONBOARDING=1 \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null

grep -qx "VPOD_DRIVE_SCOPE=sd-folder" "$tmp/state/storage.choice" ||
    fail "onboarding did not save the sd-folder scope"
grep -qx "VPOD_DRIVE_LOCATION=$tmp/sd/Music" "$tmp/state/storage.choice" ||
    fail "onboarding did not save the chosen folder"
grep -qx "VDISK=$tmp/sd/Music" "$runner_out" ||
    fail "onboarded launch did not use the chosen folder"

: > "$runner_out"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/sd" PODIUM_FM_SYSFS="$tmp/no-fm" \
    PODIUM_RAW_GADGET_NODE="$tmp/no-raw" PODIUM_RAW_GADGET_KO="$tmp/no.ko" \
    PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk iridium --print-env | grep -qx 'DRIVE_SCOPE=sd_folder' ||
    fail "saved onboarding choice not honoured on the next launch"
echo "PASS: onboarding saves and replays the storage choice"

# 7. Onboarding keeps an existing library by default and starts fresh only
#    when the user types fresh; a fresh start touches only <store>/drive.
mkdir -p "$tmp/keep-card" "$tmp/keep-card/.vpod-store/drive/iPod_Control"
printf 'vpod-store 1\n' > "$tmp/keep-card/.vpod-store/vpod-owned"
printf 'album\n' > "$tmp/keep-card/.vpod-store/drive/iPod_Control/x.mp3"
printf 'precious\n' > "$tmp/keep-card/homework.txt"

printf '1\nkeep\n' | env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/keep-card" \
    PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    VPOD_ONBOARDING=1 \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null

[ "$(cat "$tmp/keep-card/.vpod-store/drive/iPod_Control/x.mp3")" = "album" ] ||
    fail "keep (default) altered the existing library"
[ "$(cat "$tmp/keep-card/homework.txt")" = "precious" ] || fail "foreign file altered"

printf '1\nfresh\n' | env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/keep-card" \
    PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    VPOD_ONBOARDING=1 \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null

[ ! -e "$tmp/keep-card/.vpod-store/drive/iPod_Control" ] ||
    fail "fresh start did not empty the vPod drive folder"
[ "$(cat "$tmp/keep-card/homework.txt")" = "precious" ] ||
    fail "fresh start touched a file outside the store"
[ "$(cat "$tmp/keep-card/.vpod-store/vpod-owned")" = "vpod-store 1" ] ||
    fail "fresh start lost the store marker"
echo "PASS: onboarding keep/fresh start (fresh touches only the store drive)"

# 7b. Root-store onboarding: the selected card is the drive; fresh erases its
#     contents except .vpod-store, and no nested .vpod-store/drive is created.
mkdir -p "$tmp/root-card/.vpod-store" "$tmp/root-card/iPod_Control/Music"
printf 'vpod-store 1\n' > "$tmp/root-card/.vpod-store/vpod-owned"
printf 'old manifest\n' > "$tmp/root-card/.vpod-store/library.manifest"
printf 'album\n' > "$tmp/root-card/iPod_Control/Music/x.mp3"
printf 'card note\n' > "$tmp/root-card/notes.txt"

: > "$runner_out"
printf '1\nkeep\n' | env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/root-card" \
    PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    VPOD_ONBOARDING=1 \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null

grep -qx "VDISK=$tmp/root-card" "$runner_out" || fail "root-store launch did not use the selected folder"
grep -qx 'vpod-store 1' "$tmp/root-card/.vpod-store/vpod-owned" || fail "root-store marker missing"
[ "$(cat "$tmp/root-card/iPod_Control/Music/x.mp3")" = "album" ] || fail "root-store keep altered music"
[ "$(cat "$tmp/root-card/notes.txt")" = "card note" ] || fail "root-store keep altered a card file"
[ ! -e "$tmp/root-card/.vpod-store/drive" ] || fail "root store created a nested drive"

printf '1\nfresh\n' | env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/root-card" \
    PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    VPOD_ONBOARDING=1 \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null

[ ! -e "$tmp/root-card/iPod_Control" ] || fail "root-store fresh did not empty the drive"
[ ! -e "$tmp/root-card/notes.txt" ] || fail "root-store fresh did not empty selected drive content"
[ ! -e "$tmp/root-card/.vpod-store/library.manifest" ] || fail "root-store fresh kept the manifest"
[ "$(cat "$tmp/root-card/.vpod-store/vpod-owned")" = "vpod-store 1" ] || fail "root-store fresh lost the marker"
[ ! -e "$tmp/root-card/.vpod-store/drive" ] || fail "root-store fresh created a nested drive"
echo "PASS: root-store onboarding keep/fresh (selected folder is the drive)"

# 8. The app path runs on stock Y2Linux/Y2Reborn without any Iridium
#    service: no podium-library, no podium-port, no raw-gadget, no card.
: > "$runner_out"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd-2" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null

grep -qx "VDISK=$tmp/state/drive" "$runner_out" ||
    fail "without Iridium services the app must still run on the app-owned drive"
grep -qx 'VPOD_MACHINE=classic' "$runner_out" || fail "runner env missing without Iridium services"
VPOD_STATE_DIR="$tmp/state" VPOD_SD_ROOT="$tmp/no-sd-2" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk iridium --print-env | grep -qx 'CAP_USB_PASSTHROUGH=0' ||
    fail "USB passthrough must stay off without Iridium services"
echo "PASS: app path runs without Iridium services (passthrough off, app-owned drive)"

# 9. Play mode: --play keeps RepriseOS USB debug on (seeds the two setting
#    records), stages the play-launcher request for --game and defaults
#    Gaming Extras ON. Regular vPod leaves Gaming Extras OFF until enabled.
mkdir -p "$tmp/play-card"
: > "$runner_out"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/play-card" PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk reprise --play --game reprise-doom \
    "$tmp/reprise.bin" >/dev/null

grep -qx 'VPOD_PLAY=1' "$runner_out" || fail "play mode VPOD_PLAY != 1"
grep -qx 'VPOD_GAMING_EXTRAS=1' "$runner_out" || fail "Gaming Extras must default ON in Play"
grep -qx "VPOD_GAMING_DIR=$tmp/state/gaming" "$runner_out" || fail "play mode gaming dir mismatch"
grep -qx 'VPOD_GAMING_GAME=reprise-doom' "$runner_out" || fail "play mode game tag missing"
req="$tmp/play-card/Reprise/Data/Extensions/play-launcher/request"
[ "$(cat "$req" 2>/dev/null)" = "reprise-doom" ] || fail "play-launcher request not staged"
[ ! -e "$tmp/play-card/Reprise/Data/Extensions/play-launcher/status" ] || fail "old launcher status not cleared"
ud="$tmp/play-card/Reprise/Data/Extensions/usb-debug/.settings"
[ "$(od -An -tx1 "$ud/0003" | tr -s ' \n' ' ' | sed 's/^ //;s/ $//')" = "01 04 01 00 00 00" ] ||
    fail "usb-debug key 0003 not seeded as Debugging on"
[ "$(od -An -tx1 "$ud/0002" | tr -s ' \n' ' ' | sed 's/^ //;s/ $//')" = "01 04 00 00 00 00" ] ||
    fail "usb-debug key 0002 not seeded as Disk Mode off"
echo "PASS: Play mode seeds USB debug + stages the game launch request"

# Regular vPod: Gaming Extras default OFF, the persisted switch drives it.
: > "$runner_out"
rm -f "$tmp/state/gaming-extras"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd-3" PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null
if grep -q '^VPOD_GAMING_EXTRAS=' "$runner_out"; then
    fail "regular vPod must leave Gaming Extras off by default"
fi
VPOD_STATE_DIR="$tmp/state" "$here/vpod-y2reborn-launch" --gaming-extras on | grep -qx 'ok gaming-extras on' ||
    fail "--gaming-extras on did not confirm"
[ "$(cat "$tmp/state/gaming-extras")" = "on" ] || fail "--gaming-extras on not persisted"
: > "$runner_out"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd-3" PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk iridium "$tmp/reprise.bin" >/dev/null
grep -qx 'VPOD_GAMING_EXTRAS=1' "$runner_out" || fail "enabled Gaming Extras not exported"
VPOD_STATE_DIR="$tmp/state" "$here/vpod-y2reborn-launch" --gaming-extras off >/dev/null
[ "$(cat "$tmp/state/gaming-extras")" = "off" ] || fail "--gaming-extras off not persisted"
# An off switch wins even in Play.
: > "$runner_out"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_RUNNER_OUT="$runner_out" VPOD_RUNNER="$fake_runner" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd-3" PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    "$here/vpod-y2reborn-launch" --sdk reprise --play "$tmp/reprise.bin" >/dev/null
if grep -q '^VPOD_GAMING_EXTRAS=' "$runner_out"; then
    fail "explicitly disabled Gaming Extras must stay off in Play"
fi
echo "PASS: Gaming Extras default and persisted switch (on/off)"

# Persisted mode from the panel's System screen.
printf 'accurate\n' > "$tmp/state/mode"
out_m=$(VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd-3" PODIUM_FM_SYSFS="$tmp/no-fm" \
    "$here/vpod-y2reborn-launch" --sdk iridium --print-env)
echo "$out_m" | grep -qx 'VPOD_EMU_MODE=accurate' || fail "persisted mode not honoured"
echo "$out_m" | grep -qx 'VPOD_CLASSIC_RAM_MB=64' || fail "accurate persisted mode RAM != 64"
rm -f "$tmp/state/mode"
echo "PASS: persisted emulation mode"

# 10. --ui starts the Reborn panel around the guest with the prepared env
#     (splash/shelf/onboarding/Get More/Gaming Extras/System), passing the
#     drive, state, install bridge, runner invocation and frames fifo.
fake_panel="$tmp/fake-panel"
panel_out="$tmp/panel.out"
cat > "$fake_panel" <<'EOF'
#!/bin/sh
printf '%s\n' "$@" > "$FAKE_PANEL_OUT"
EOF
chmod +x "$fake_panel"
: > "$panel_out"
env -i PATH="$PATH" HOME="$tmp" \
    FAKE_PANEL_OUT="$panel_out" VPOD_PANEL="$fake_panel" \
    VPOD_STATE_DIR="$tmp/state" VPOD_RELEASE_DIR="$tmp/rel" \
    VPOD_SD_ROOT="$tmp/no-sd-3" PODIUM_LIBRARY_TOOL="$tmp/no-lib" \
    PODIUM_FM_SYSFS="$tmp/no-fm" PODIUM_RAW_GADGET_NODE="$tmp/no-raw" \
    PODIUM_RAW_GADGET_KO="$tmp/no.ko" PODIUM_PORT_TOOL="$tmp/no-port" \
    VPOD_PANEL_FB="$tmp/panel.fb" \
    "$here/vpod-y2reborn-launch" --sdk reprise --ui --play --game reprise-doom \
    "$tmp/reprise.bin" >/dev/null
grep -qx -- "--play" "$panel_out" || fail "UI Play mode did not pass --play"
grep -qx 'reprise-doom' "$panel_out" || fail "UI Play mode did not pass the game id"
grep -qx -- "--fb" "$panel_out" && grep -qx "$tmp/panel.fb" "$panel_out" || fail "UI did not pass the panel buffer"
grep -qx "$tmp/state" "$panel_out" || fail "UI did not pass the state dir"
grep -qx "$tmp/state/tmp" "$panel_out" || fail "UI did not pass the runner tmp"
grep -q "reprise.bin" "$panel_out" || fail "UI did not pass the runner invocation"
grep -q "vpod-y2reborn-install-ctl" "$panel_out" || fail "UI did not pass the Get More bridge"
echo "PASS: --ui wraps the guest in the Reborn panel"

# 11. The package's other test suites (wheel mapping, Get More bridge, panel
#     UI) run here too so the host self-test is the package's one gate.
sh "$here/test-y2reborn-wheel.sh" >/dev/null
sh "$here/test-y2reborn-play.sh" >/dev/null
sh "$here/test-y2reborn-panel.sh" >/dev/null
echo "PASS: wheel mapping, Get More bridge and panel UI suites"

echo "test-y2reborn-sdk: ok"
