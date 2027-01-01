#!/bin/sh
# Self-test for the Iridium Y2 host contract (no player hardware needed).
set -eu

here=$(cd "$(dirname "$0")" && pwd)

python3 - "$here" <<'PY'
import json, pathlib, sys

root = pathlib.Path(sys.argv[1])
d = json.loads((root / "host-capabilities.json").read_text())
assert d["schema"] == "org.vpod.host-capabilities/v0"
assert d["target"] == "iridium-y2"
assert d["hardware"]["fm_radio"]["optional"] is True
assert d["hardware"]["fm_radio"]["inactive_when_absent"] is True
r = d["reborn"]
assert r["installable_from_menu"] is True
assert r["acknowledgement_required"] is True
for item in ("mtp_usb_differences", "library_media_available", "exclusive_quick_menu_gesture"):
    assert item in r["acknowledgement_covers"], item
assert r["media_library_available_in_reborn"] is True
assert r["works_on_single_firmware_flavour"] is True
assert r["exclusive_interface"] is True
assert r["exclusive_flag"] == "/data/iridium/reborn-gui-mode"
qm = r["quick_menu"]
assert "menu+select" in qm["combos"], qm
assert "power" in qm["combos"], qm
assert qm["power_hold_ms"] == 3000
assert qm["reborn_power_menu_preserved"] is True
for asset in ("logos", "battery_charging", "preboot_screens"):
    assert asset in r["branding_preserved"], asset
assert r["upstream_tracking"]["policy"].startswith("selective")

# Wave 1 capability contract: the device surfaces and shared capabilities.
assert d["display"]["guest_fill"] is True
assert d["input"]["wheel_pads"] == 15 and d["input"]["wheel_positions_per_turn"] == 30
assert d["input"]["touch"] is False
qm = d["quick_menu"]
assert "menu+select" in qm["combos"] and "power" in qm["combos"], qm
assert qm["power_hold_ms"] == 500
surf = d["surface"]
assert surf["panel_owner"] == "iridium" and surf["vpod_paints_shell"] is False
for ext in ("extension-manager", "play-launcher", "reprise-update"):
    assert ext in surf["in_guest_extensions"], ext
gx = d["gaming_extras"]
assert gx["runner_core"] is True
assert gx["default"] == "ON-in-Play-OFF-in-vPod"
for var in ("VPOD_GAMING_EXTRAS", "VPOD_GAMING_DIR", "VPOD_GAMING_GAME"):
    assert var in gx["env"], var
np = d["now_playing"]
assert "FRAMEOUT_EVENT_TRACK" in np["events"]
assert np["file"].endswith("nowplaying")
fl = d["flavour"]
assert fl["variant"] == "direct" and fl["store_variant"] is False
assert (root / "parity-status.json").is_file()
status = json.loads((root / "parity-status.json").read_text())
assert status["schema"] == "org.vpod.parity-status/v1"
assert status["variant"] == "iridium-y2"
assert len(status["capabilities"]) == 27
for cap in ("C25", "C26"):
    assert status["capabilities"][cap]["status"] == "excluded-by-hardware", cap
for cap in ("C06", "C07", "C08", "C09"):
    assert status["capabilities"][cap]["status"] in ("partial", "implemented"), cap

for doc in ("README.md", "REPO-SPLIT.md"):
    text = (root / doc).read_text()
    assert text.strip(), doc
split = (root / "REPO-SPLIT.md").read_text()
for phrase in ("iridium-linux-src", "y1", "norocoral"):
    assert phrase in split, phrase
assert "never rewritten" in split.lower() or "no history rewrite" in split.lower()
print("PASS: iridium-y2 contract")
PY

echo "test-iridium-contract: ok"
