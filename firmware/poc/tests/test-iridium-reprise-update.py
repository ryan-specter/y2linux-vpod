#!/usr/bin/env python3
"""Offline check of the Iridium-side RepriseOS updater (iridium-reprise-update).

Exercises the paths that decide what reaches the guest, with no network: a
release bundle that verifies, one that does not, an install that keeps the
previous set and carries forward an extension the release does not ship, the
rollback that puts it back, a source with no extension, the `--status` line a
player with no Wi-Fi prints, and the same install/verify/rollback against a disk
image through mtools, which needs no root and no mount.

    firmware/poc/tests/test-iridium-reprise-update.py   prints ok, or the failure
"""
from __future__ import annotations

import hashlib
import importlib.machinery
import importlib.util
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TOOL = ROOT / "firmware" / "poc" / "iridium-reprise-update"


def load(module_path: Path):
    """Import the updater as a module so its functions can be called directly."""
    spec = importlib.util.spec_from_loader(
        "iridium_reprise_update", importlib.machinery.SourceFileLoader(
            "iridium_reprise_update", str(module_path)))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def bundle(tmp: Path, blobs: dict[str, bytes], corrupt: bool = False) -> bytes:
    """A release zip in the published shape: manifest plus <sha256>.blob."""
    buffer = io.BytesIO()
    files = {}
    with zipfile.ZipFile(buffer, "w") as archive:
        for key, body in blobs.items():
            digest = hashlib.sha256(body).hexdigest()
            files[key] = digest
            archive.writestr(f"{digest}.blob", body if not corrupt else body + b"x")
        archive.writestr("manifest.json", json.dumps({
            "schema": 2, "version": "9.9.9",
            "components": {"extensions": {"files": files}}}))
    return buffer.getvalue()


def fat_image(path: Path, sectors: int = 60000, start: int = 2048) -> None:
    """An MBR disk whose first partition is a FAT32 volume at LBA `start`."""
    volume = path.with_suffix(".vol")
    subprocess.run(["mkfs.vfat", "-F", "32", "-C", str(volume), str(sectors)],
                   check=True, capture_output=True)
    mbr = bytearray(512)
    struct.pack_into("<II", mbr, 446 + 8, start, sectors)
    mbr[446 + 4] = 0x0C
    mbr[510:512] = b"\x55\xaa"
    with path.open("wb") as handle:
        handle.write(mbr)
        handle.seek(start * 512)
        handle.write(volume.read_bytes())
    volume.unlink()


def fail(message: str):
    print("fail: " + message)
    raise SystemExit(1)


def main() -> int:
    tool = load(TOOL)
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        tool.VERSION = tmp / "REPRISE-VERSION"          # never the player's file
        out = tmp / "state"

        data = {"homebrew": b"H" * 200, "eu_volume_limit": b"E" * 100,
                "battery_percentage": b"B" * 50}
        count = tool.install_bundle(bundle(tmp, data), out, "v9.9.9")
        if count != 2:
            fail(f"a good bundle installed {count} extensions, expected 2")
        for ext in ("homebrew.rvx", "eu-volume-limit.rvx"):
            if not (out / ext).is_file():
                fail(f"{ext} was not written")
        record = json.loads(tool.VERSION.read_text())
        if record.get("tag") != "v9.9.9":
            fail("the version marker does not name the release")
        if (out / "battery-percentage.rvx").exists():
            fail("the excluded battery percentage extension was written")
        if "battery-percentage" in record.get("extensions", {}):
            fail("the excluded battery percentage extension was recorded")

        bad = tmp / "bad"
        try:
            tool.install_bundle(bundle(tmp, data, corrupt=True), bad, "v9.9.9")
        except SystemExit as exit_code:
            if exit_code.code != 1:
                fail(f"a corrupt bundle exited {exit_code.code}, expected 1")
        else:
            fail("a corrupt bundle was accepted")
        if any(bad.glob("*.rvx")):
            fail("a corrupt bundle left extensions on disk")

        volume = tmp / "volume"
        (volume / "Reprise" / "Extensions").mkdir(parents=True)
        (volume / "Reprise" / "Extensions" / "previous.rvx").write_bytes(b"OLD")
        (volume / "Reprise" / "Extensions" / "vendor.rvx").write_bytes(b"VENDOR")
        (volume / "Reprise" / "Extensions" / "battery-percentage.rvx").write_bytes(b"PCT")
        installed = tool.install(volume, out, "v9.9.9")
        if installed != 2:
            fail(f"install wrote {installed} extensions, expected 2")
        live = sorted(p.name for p in (volume / "Reprise" / "Extensions").glob("*.rvx"))
        if live != ["eu-volume-limit.rvx", "homebrew.rvx", "previous.rvx", "vendor.rvx"]:
            fail(f"the live set is {live}, expected the new two and the two kept files")
        old = volume / "Reprise" / "Extensions.old"
        if not (old / "previous.rvx").is_file():
            fail("the previous set was not kept as the rollback point")
        if (volume / "Reprise" / "reprise-version").read_text().strip() != "v9.9.9":
            fail("the volume marker was not written")

        back = tool.rollback(volume)
        if back != 2 or not (volume / "Reprise" / "Extensions" / "previous.rvx").is_file():
            fail(f"rollback returned {back} and the old set is not live")
        live = sorted(p.name for p in (volume / "Reprise" / "Extensions").glob("*.rvx"))
        if live != ["previous.rvx", "vendor.rvx"]:
            fail(f"after rollback the live set is {live}, expected the previous two")
        if (volume / "Reprise" / "reprise-version").exists():
            fail("the release tag survived a rollback to a set that had none")
        if (volume / "Reprise" / "Extensions" / "battery-percentage.rvx").exists():
            fail("the excluded battery percentage extension came back on rollback")

        # The RepriseOS row asks for an update by writing this file into its own
        # extension folder; the Iridium side reads it on the next start.
        asked = volume / "Reprise/Data/Extensions/reprise-update/request"
        asked.parent.mkdir(parents=True)
        asked.write_text("latest\n")
        if not tool.request_pending(volume):
            fail("the request file the guest writes was not seen")
        asked.unlink()
        if tool.request_pending(volume):
            fail("a cleared request was still pending")

        empty = tmp / "empty"
        empty.mkdir()
        before = sorted(p.name for p in (volume / "Reprise" / "Extensions").glob("*.rvx"))
        try:
            tool.install(volume, empty, None)
        except SystemExit as exit_code:
            if exit_code.code != 1:
                fail("an empty source did not stop the install")
        else:
            fail("a source with no .rvx was installed")
        after = sorted(p.name for p in (volume / "Reprise" / "Extensions").glob("*.rvx"))
        if before != after:
            fail("a refused install changed the live set")

        # A player on the real library view keeps /Reprise/Extensions on the
        # vPod volume, which only iridium-vpod opens; classic-disk.img is not
        # used even when it exists. The stub records its calls, gives the
        # "mounted" folder an existing extension, and keeps what was written.
        calls, kept = tmp / "vpod-calls", tmp / "vpod-volume"
        stub = tmp / "iridium-vpod"
        stub.write_text(
            "#!/bin/sh\n"
            f'echo "$*" >> "{calls}"\n'
            'case "$1" in\n'
            'mount) [ -n "${VPOD_REFUSE:-}" ] && { echo "a guest is running" >&2; exit 2; }\n'
            '       mkdir -p "$2/Reprise/Extensions" && printf OLD > "$2/Reprise/Extensions/previous.rvx";;\n'
            f'umount) rm -rf "{kept}" && cp -R "$2" "{kept}";;\n'
            'esac\n')
        stub.chmod(0o755)
        view = tmp / "classic.extents"
        view.write_text("0 1 classic-view.img 0\n")
        decoy = tmp / "classic-disk.img"
        decoy.write_bytes(b"not a disk")
        tool.VIEW, tool.VPOD, tool.DISK = view, str(stub), decoy
        with tool.guest_volume() as opened:
            tool.install(opened, out, None)
        lines = calls.read_text().splitlines()
        if len(lines) != 2 or not (lines[0].startswith("mount ") and lines[0].endswith(" rw")) \
                or lines[1] != "umount " + lines[0].split()[1]:
            fail(f"the vPod volume was not mounted read-write and released: {lines}")
        live = sorted(p.name for p in (kept / "Reprise" / "Extensions").glob("*.rvx"))
        if live != ["eu-volume-limit.rvx", "homebrew.rvx", "previous.rvx"]:
            fail(f"the vPod volume holds {live} after the install")
        if decoy.read_bytes() != b"not a disk":
            fail("classic-disk.img was touched on a player that boots the view")

        # iridium-vpod's refusal (a guest running, the drive on USB) is the
        # tool's answer, and nothing is installed.
        os.environ["VPOD_REFUSE"] = "1"
        try:
            with tool.guest_volume() as opened:
                fail("a refused mount was used")
        except SystemExit as exit_code:
            if exit_code.code != 1:
                fail(f"a refused vPod mount exited {exit_code.code}, expected 1")
        finally:
            del os.environ["VPOD_REFUSE"]

        tool.VIEW, tool.DISK = tmp / "no-view", tmp / "no-disk.img"
        try:
            tool.guest_volume()
        except SystemExit as exit_code:
            if exit_code.code != 1:
                fail("a player with neither disk did not stop")
        else:
            fail("a player with neither disk got a volume")

        # The same install, verify and rollback on a disk image, through mtools:
        # no root, no loop mount, and the rollback point lives on the disk.
        image = tmp / "disk.img"
        if all(shutil.which(binary) for binary in ("mkfs.vfat", "mdir", "mcopy", "mdel")):
            fat_image(image)
            tool.image_install(image, out, "v9.9.9")
            first = tool.image_entries(image, "/Reprise/Extensions")
            if sorted(first) != ["eu-volume-limit.rvx", "homebrew.rvx"]:
                fail(f"the image holds {sorted(first)} after the first install")
            second = tmp / "second"
            second.mkdir()
            (second / "clicker-modes.rvx").write_bytes(b"C" * 40)
            tool.image_install(image, second, "v9.9.10")
            after = tool.image_entries(image, "/Reprise/Extensions")
            if sorted(after) != ["clicker-modes.rvx", "eu-volume-limit.rvx", "homebrew.rvx"]:
                fail(f"the image holds {sorted(after)} after the second install")
            if tool.image_hash(image, "/Reprise/Extensions", "homebrew.rvx") != \
                    hashlib.sha256(b"H" * 200).hexdigest():
                fail("a carried-forward file does not hash to the file that shipped it")
            if tool.image_hash(image, "/Reprise/Extensions.old", "homebrew.rvx") != \
                    hashlib.sha256(b"H" * 200).hexdigest():
                fail("the rollback folder does not hold the set that was live before")
            base = f"{image}@@{tool.fat_offset(image)}"
            if tool.mtools("mtype", "-i", base, "::/Reprise/reprise-version").strip() != b"v9.9.10":
                fail("the image does not carry the release tag it was given")
            if tool.image_rollback(image) != 2:
                fail("the image rollback did not return the previous two extensions")
            back = tool.image_entries(image, "/Reprise/Extensions")
            if sorted(back) != ["eu-volume-limit.rvx", "homebrew.rvx"]:
                fail(f"after the image rollback the folder holds {sorted(back)}")
            if tool.image_hash(image, "/Reprise/Extensions", "homebrew.rvx") != \
                    hashlib.sha256(b"H" * 200).hexdigest():
                fail("the rolled-back file does not hash to the released one")
            base = f"{image}@@{tool.fat_offset(image)}"
            if tool.mtools("mtype", "-i", base, "::/Reprise/reprise-version").strip() != b"v9.9.9":
                fail("the image tag did not roll back with the set")
        else:
            print("skip: mkfs.vfat or mtools is not here, image round trip not run")

    env = dict(os.environ, IRIDIUM_REPRISE_API="https://127.0.0.1:9/latest")
    result = subprocess.run([sys.executable, str(TOOL), "--status"],
                            capture_output=True, text=True, env=env)
    text = result.stdout + result.stderr
    if "offline" not in text or "fallback" not in text:
        fail("--status without a network printed:\n" + text)
    print("ok: verified install, corrupt bundle refused, previous set kept, "
          "unshipped extension carried forward, rollback restores it, empty source "
          "refused, vPod volume opened through iridium-vpod, offline status reported, "
          "image install/rollback verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
