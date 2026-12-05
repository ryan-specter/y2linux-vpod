#!/usr/bin/env python3
"""Repeatable checks for the desktop launcher and its data-image injection.

Run from the project root:

    python3 firmware/test_iridium_data.py -v

The injection test builds a small desktop tar in a temporary directory, runs
the same ``desktop_entries`` used by the image builder, and reads the result
back.  It deliberately supplies a stale source launcher: the overlay must
replace it, not lose to it.  The launcher tests execute temporary copies with
a fake Firefox path, so they do not need the player, X, or the real browser.
"""
from __future__ import annotations

import io
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import iridium_data  # noqa: E402  (the module lives beside this test)

LAUNCHER = ROOT / "poc" / "desktop-overlay" / "usr" / "bin" / "xdg-open"
IMAGE_NAME = "iridium/desktop/usr/bin/xdg-open"


def make_desktop_tar(path: Path, files: dict[str, bytes]) -> None:
    """Write a minimal desktop tar, with or without an xdg-open."""
    with tarfile.open(path, "w") as tar:
        for name in ("desktop", "desktop/usr", "desktop/usr/bin",
                     "desktop/home", "desktop/home/iridium"):
            info = tarfile.TarInfo(name)
            info.type, info.mode = tarfile.DIRTYPE, 0o755
            tar.addfile(info)
        for name, data in files.items():
            info = tarfile.TarInfo(name)
            info.mode, info.uid, info.gid = 0o755, 1000, 100
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))


class InjectionTests(unittest.TestCase):
    """The overlay must fail closed when absent and always beat a stale file."""

    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.src = self.dir / "desktop.tar"
        self.out = self.dir / "data.tar"

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def _inject(self, files: dict[str, bytes], overlay_dir: Path | None = None) -> None:
        make_desktop_tar(self.src, files)
        with tarfile.open(self.out, "w") as tar:
            if overlay_dir is None:
                iridium_data.desktop_entries(self.src, tar)
            else:
                with mock.patch.object(iridium_data, "OVERLAY_DIR", overlay_dir):
                    iridium_data.desktop_entries(self.src, tar)

    def _launcher(self) -> tuple[tarfile.TarInfo, bytes]:
        with tarfile.open(self.out) as tar:
            names = [m.name for m in tar if m.name == IMAGE_NAME]
            self.assertEqual(names, [IMAGE_NAME], "exactly one launcher must be written")
            member = tar.getmember(IMAGE_NAME)
            return member, tar.extractfile(member).read()

    def test_missing_overlay_fails_even_with_source_launcher(self) -> None:
        empty_overlay = self.dir / "empty-overlay"
        (empty_overlay / "usr" / "bin").mkdir(parents=True)
        with self.assertRaises(SystemExit) as raised:
            make_desktop_tar(self.src, {"desktop/usr/bin/xdg-open": b"stale\n"})
            with tarfile.open(self.out, "w") as tar:
                with mock.patch.object(iridium_data, "OVERLAY_DIR", empty_overlay):
                    iridium_data.desktop_entries(self.src, tar)
        self.assertIn("desktop overlay is missing", str(raised.exception))

    def test_stale_launcher_is_replaced(self) -> None:
        self._inject({"desktop/usr/bin/xdg-open": b"#!/bin/sh\necho STALE\n"})
        member, data = self._launcher()
        expected = LAUNCHER.read_bytes()
        self.assertEqual(data, expected)
        self.assertNotIn(b"STALE", data)
        self.assertEqual(member.mode & 0o777, 0o755)
        self.assertEqual((member.uid, member.gid), (0, 0))
        self.assertEqual(member.uname, "")

    def test_absent_launcher_is_added(self) -> None:
        self._inject({})
        _, data = self._launcher()
        self.assertEqual(data, LAUNCHER.read_bytes())

    def test_matching_launcher_is_not_duplicated(self) -> None:
        self._inject({"desktop/usr/bin/xdg-open": LAUNCHER.read_bytes()})
        _, data = self._launcher()
        self.assertEqual(data, LAUNCHER.read_bytes())

    def test_overlay_parent_directory_mode_is_normalized(self) -> None:
        """A private source-tar directory must not hide the overlay theme."""
        with tarfile.open(self.src, "w") as tar:
            for name, mode in (("desktop", 0o755), ("desktop/etc", 0o755),
                               ("desktop/etc/xdg", 0o700),
                               ("desktop/etc/xdg/rofi", 0o700)):
                info = tarfile.TarInfo(name)
                info.type, info.mode = tarfile.DIRTYPE, mode
                tar.addfile(info)
        with tarfile.open(self.out, "w") as tar:
            iridium_data.desktop_entries(self.src, tar)
        with tarfile.open(self.out) as tar:
            member = tar.getmember("iridium/desktop/etc/xdg/rofi")
        self.assertEqual(member.mode & 0o777, 0o755)

    def test_brasero_and_gemini_stripped_and_overlay_injected(self) -> None:
        self._inject({
            "desktop/usr/bin/brasero": b"ELF",
            "desktop/usr/share/brasero/ui.xml": b"<ui/>",
            "desktop/usr/lib/rhythmbox/plugins/cd-recorder/libcd-recorder.so": b"ELF",
            "desktop/usr/share/applications/brasero.desktop": b"[Desktop Entry]\nExec=brasero\n",
            "desktop/usr/share/applications/iridium-gemini.desktop": b"[Desktop Entry]\nExec=iridium-ai\n",
            "desktop/etc/skel/Desktop/gemini.desktop": b"[Desktop Entry]\nExec=iridium-ai\n",
            "desktop/usr/bin/rhythmbox": b"KEEP_ME",
        })
        with tarfile.open(self.out) as tar:
            names = set(tar.getnames())
            self.assertNotIn("iridium/desktop/usr/bin/brasero", names)
            self.assertNotIn("iridium/desktop/usr/share/brasero/ui.xml", names)
            self.assertNotIn("iridium/desktop/usr/share/applications/iridium-gemini.desktop", names)
            self.assertNotIn("iridium/desktop/etc/skel/Desktop/gemini.desktop", names)
            self.assertIn("iridium/desktop/usr/bin/rhythmbox", names)
            self.assertIn("iridium/desktop/usr/bin/iridium-ctl", names)
            self.assertIn("iridium/desktop/usr/bin/iridium-y2-settings", names)
            self.assertIn("iridium/desktop/usr/bin/iridium-youtube-desktop", names)
            self.assertIn("iridium/desktop/usr/bin/iridium-tray", names)
            self.assertIn("iridium/desktop/usr/bin/rofi", names)
            self.assertIn("iridium/desktop/usr/lib/libxcb-cursor.so.0", names)
            self.assertIn("iridium/desktop/etc/xdg/rofi/iridium.rasi", names)
            bdesk = tar.extractfile("iridium/desktop/usr/share/applications/brasero.desktop").read()
            self.assertIn(b"NoDisplay=true", bdesk)
            adesk = tar.extractfile("iridium/desktop/usr/share/applications/iridium-apps.desktop").read()
            self.assertIn(b"Exec=iridium-appmenu", adesk)
            self.assertIn(b"NoDisplay=true", adesk)


class FullBuildTests(unittest.TestCase):
    """The overlay must survive the actual mke2fs image path, not just the tar."""

    @unittest.skipUnless(all(shutil.which(tool) for tool in
                             ("mke2fs", "debugfs", "dumpe2fs", "e2fsck")),
                         "e2fsprogs are needed for the full data-image check")
    def test_build_contains_overlay_launcher(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            release = root / "Y2DATA.img"
            subprocess.run([
                "mke2fs", "-q", "-F", "-t", "ext4", "-b", "4096", "-I", "256",
                "-N", "1200", "-L", "TESTDATA", "-U", "00000000-0000-0000-0000-000000000001",
                str(release), "16384",
            ], check=True, capture_output=True)
            desktop = root / "desktop.tar"
            make_desktop_tar(desktop, {"desktop/usr/bin/xdg-open": b"#!/bin/sh\necho STALE\n"})
            out = root / "out.img"
            iridium_data.build(release, desktop, out)

            dump = root / "launcher"
            subprocess.run(["debugfs", "-R",
                            f'dump "/iridium/desktop/usr/bin/xdg-open" {dump}',
                            str(out)], check=True, capture_output=True)
            self.assertEqual(dump.read_bytes(), LAUNCHER.read_bytes())
            self.assertNotIn(b"STALE", dump.read_bytes())


class LauncherTests(unittest.TestCase):
    """A launcher that cannot start a browser must return failure."""

    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.source = LAUNCHER.read_text()
        self.firefox = self.dir / "firefox"
        self.firefox.write_text("#!/bin/sh\nexit 1\n")
        self.firefox.chmod(0o755)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def _copy(self, firefox: Path | str) -> Path:
        text = self.source.replace("/usr/lib/firefox-esr/firefox-esr", str(firefox))
        script = self.dir / "xdg-open"
        script.write_text(text)
        script.chmod(0o755)
        return script

    def _run(self, script: Path, *args: str, path: str | None = None) -> subprocess.CompletedProcess:
        env = dict(os.environ)
        env["PATH"] = path if path is not None else env.get("PATH", "/usr/bin:/bin")
        return subprocess.run(["/bin/sh", str(script), *args], capture_output=True,
                              text=True, env=env)

    def test_missing_browser_returns_failure(self) -> None:
        script = self._copy(self.dir / "not-installed")
        result = self._run(script, "https://example.com/")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Firefox is not installed", result.stderr)

    def test_immediate_browser_launch_failure_returns_failure(self) -> None:
        # A fake setsid exits immediately, so the launcher cannot claim the
        # page opened.  This models a browser that dies during startup.
        bin_dir = self.dir / "bin"
        bin_dir.mkdir()
        setsid = bin_dir / "setsid"
        setsid.write_text("#!/bin/sh\nexit 1\n")
        setsid.chmod(0o755)
        script = self._copy(self.firefox)
        result = self._run(script, "https://example.com/",
                           path=f"{bin_dir}:/usr/bin:/bin")
        self.assertEqual(result.returncode, 1)

    def test_missing_setsid_returns_failure(self) -> None:
        script = self._copy(self.firefox)
        result = self._run(script, "https://example.com/", path="/nonexistent")
        self.assertEqual(result.returncode, 1)
        self.assertIn("setsid is not available", result.stderr)

    def test_missing_url_is_usage_error(self) -> None:
        result = self._run(self._copy(self.firefox))
        self.assertEqual(result.returncode, 2)
        self.assertIn("usage: xdg-open URL", result.stderr)


if __name__ == "__main__":
    unittest.main()
