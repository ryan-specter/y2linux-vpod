#!/usr/bin/env python3
"""Offline check of the Iridium-side RepriseOS updater (iridium-reprise-update).

Exercises the paths that decide what reaches the guest, with no network and no
mount: a release bundle that verifies, one that does not, an install that keeps
the previous set, the rollback that puts it back, a source with no extension,
and the `--status` line a player with no Wi-Fi prints.

    firmware/poc/tests/test-iridium-reprise-update.py   prints ok, or the failure
"""
from __future__ import annotations

import hashlib
import importlib.machinery
import importlib.util
import io
import json
import os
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


def fail(message: str):
    print("fail: " + message)
    raise SystemExit(1)


def main() -> int:
    tool = load(TOOL)
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        tool.VERSION = tmp / "REPRISE-VERSION"          # never the player's file
        out = tmp / "state"

        data = {"homebrew": b"H" * 200, "eu_volume_limit": b"E" * 100}
        count = tool.install_bundle(bundle(tmp, data), out, "v9.9.9")
        if count != 2:
            fail(f"a good bundle installed {count} extensions, expected 2")
        for ext in ("homebrew.rvx", "eu-volume-limit.rvx"):
            if not (out / ext).is_file():
                fail(f"{ext} was not written")
        record = json.loads(tool.VERSION.read_text())
        if record.get("tag") != "v9.9.9":
            fail("the version marker does not name the release")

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
        installed = tool.install(volume, out, "v9.9.9")
        if installed != 2:
            fail(f"install wrote {installed} extensions, expected 2")
        live = sorted(p.name for p in (volume / "Reprise" / "Extensions").glob("*.rvx"))
        if live != ["eu-volume-limit.rvx", "homebrew.rvx"]:
            fail(f"the live set is {live}, expected only the new two")
        old = volume / "Reprise" / "Extensions.old"
        if not (old / "previous.rvx").is_file():
            fail("the previous set was not kept as the rollback point")
        if (volume / "Reprise" / "reprise-version").read_text().strip() != "v9.9.9":
            fail("the volume marker was not written")

        back = tool.rollback(volume)
        if back != 1 or not (volume / "Reprise" / "Extensions" / "previous.rvx").is_file():
            fail(f"rollback returned {back} and the old set is not live")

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

    env = dict(os.environ, IRIDIUM_REPRISE_API="https://127.0.0.1:9/latest")
    result = subprocess.run([sys.executable, str(TOOL), "--status"],
                            capture_output=True, text=True, env=env)
    text = result.stdout + result.stderr
    if "offline" not in text or "fallback" not in text:
        fail("--status without a network printed:\n" + text)
    print("ok: verified install, corrupt bundle refused, previous set kept, "
          "rollback restores it, empty source refused, offline status reported")
    return 0


if __name__ == "__main__":
    sys.exit(main())
