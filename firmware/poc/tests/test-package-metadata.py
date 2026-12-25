#!/usr/bin/env python3
"""The package metadata, Updater icon, experience contract and recovery doc."""
import configparser
import importlib.util
import sys
import tempfile
from pathlib import Path

firmware = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(firmware))
spec = importlib.util.spec_from_file_location(
    "make_flash_package", firmware / "make-flash-package.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    out = tmp / "package"
    out.mkdir()
    module.write_fw_package(out, name="Iridium Full", version="1.0-beta.1",
                            description="First install for the Y2.\nLeaves the card alone.",
                            icon=module.UPDATE_ICON_IRIDIUM)
    parser = configparser.ConfigParser(interpolation=None)
    parser.read(out / "fw_package.ini")
    section = parser["fw_package"]
    assert section["name"] == "Iridium Full"
    assert section["version"] == "1.0-beta.1"
    assert section["model"] == "Y2"
    assert section["type"] == "Stock"
    assert section["description"] == "First install for the Y2. Leaves the card alone."
    assert (out / "updater.png").read_bytes() == module.UPDATE_ICON_IRIDIUM.read_bytes()

    for name in ("install.md", "VPOD-FLASH.md", "flash-mtkclient.py"):
        (out / name).write_text("generated")
    (out / "recovery.md").write_text(
        "root filesystem and the Reborn\nplayer, in about a minute.\n"
        "approve it again (Y2Reborn #192).\n(Reborn draws frames and answers).\n")
    module.sanitize_recovery_doc(out)
    assert "reborn" not in (out / "recovery.md").read_text().lower()
    (out / "recovery.md").write_text("Reborn fallback")
    module.sanitize_recovery_doc(out)
    assert "reborn" not in (out / "recovery.md").read_text().lower()

    release = tmp / "release"
    release.mkdir()
    (release / "BOOTIMG.img").write_bytes(b"image")
    (release / "recovery.md").write_text("upstream")
    (release / "fw_package.ini").write_text("old")
    (release / "updater.png").write_bytes(b"old")
    (release / "updater.jpg").write_bytes(b"old")
    (out / "BOOTIMG.img").write_bytes(b"image")
    (out / "logo.bin").write_bytes(b"logo")
    files = module.package_files(release, out)
    assert all(p.is_file() for p in files), [p for p in files if not p.is_file()]
    names = {p.relative_to(out).as_posix() for p in files}
    for name in ("install.md", "VPOD-FLASH.md", "flash-mtkclient.py", "recovery.md", "BOOTIMG.img"):
        assert name in names, name
    for name in ("fw_package.ini", "updater.png", "updater.jpg"):
        assert name not in names, name

    stage = tmp / "stage"
    module.stage_experience(
        stage, single="reprise", label="RepriseOS", systems="reprise",
        desktop=False, reborn=False, splash=True,
        features={"remote": True, "packages": False, "youtube": True, "wireless": True})
    contract = (stage / "data/podium/experience").read_text()
    for line in ("single=reprise", "label=RepriseOS", "systems=reprise", "desktop=no",
                 "reborn=no", "remote=yes", "packages=no", "youtube=yes", "wireless=yes",
                 "splash=splash.fb"):
        assert line in contract, line

    assert module.firmware_name("Iridium Full", None, "", "iridium") == "Iridium Full"
    assert module.firmware_name(None, None, "", "iridium") == "Iridium"
    assert module.firmware_name(None, "RepriseOS", "reprise", "ipod") == "RepriseOS"
    assert module.firmware_name(None, None, "reprise", "ipod") == "RepriseOS"
    assert module.firmware_name("  Iridium   Full ", None, "", "iridium") == "Iridium Full"
    try:
        module.firmware_name("   ", None, "", "iridium")
    except SystemExit:
        pass
    else:
        raise SystemExit("firmware_name accepted an empty name")

    for icon in (module.UPDATE_ICON_IRIDIUM, module.UPDATE_ICON_REPRISEOS):
        assert module.png_size(icon) == (512, 512), icon
    bad = tmp / "bad.png"
    bad.write_bytes(b"not a png")
    try:
        module.write_fw_package(out, name="Bad", version="1", description="d", icon=bad)
    except SystemExit:
        pass
    else:
        raise SystemExit("write_fw_package accepted a non-PNG icon")

print("package metadata, icon, experience contract and recovery doc pass")
