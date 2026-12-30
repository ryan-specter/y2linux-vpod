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
