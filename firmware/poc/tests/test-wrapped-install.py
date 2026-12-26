#!/usr/bin/env python3
"""test-wrapped-install: Rockbox Wrapped lands in a build's folder only when
its plugin API matches the build's own plugins.

Why: Wrapped is the payload a host uses to try installing an iPod Rockbox
plugin over USB and see it in the running firmware. A ".rock" built for another
plugin API does not link, so the installer must choose the asset by the
build's full 12-byte plugin header (magic, target/plugin-API word, load
address), never by file name or by assuming one asset fits all builds. A
build without plugins gets none, and the outer firmware must still lose
exactly its 8-byte header.

This runs the real installer functions against the cached release zips; a host
without that cache skips the zip part (the API selection is still checked).
"""
import importlib.util
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent.parent
CACHE = FIRMWARE / ".cache"
ZIPS = CACHE / "rockbox"


def fail(message):
    """Print the failure and exit 1 (the runner reads only the status)."""
    print(f"FAIL: {message}", file=sys.stderr)
    raise SystemExit(1)


def load_installer():
    """Import firmware/install-vpod.py as a module without running main()."""
    if str(FIRMWARE) not in sys.path:
        sys.path.insert(0, str(FIRMWARE))
    spec = importlib.util.spec_from_file_location("install_vpod", FIRMWARE / "install-vpod.py")
    if spec is None or spec.loader is None:
        fail("cannot load install-vpod.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


vpod = load_installer()

# A plugin header: the Rockbox plugin magic ("KcoR" in file order), the
# target and plugin API word, then the load address.  A ".rock" links only
# when all twelve bytes match the build's own plugins.
MAGIC = b"KcoR"
LOAD = b"\x00\x00\xf8\x03"

# ---- the asset is chosen by the plugin API byte, not by name ----
wrapped_4 = vpod.wrapped_asset(MAGIC + b"\x0f\x00\x11\x01" + LOAD)
if not wrapped_4 or wrapped_4[:4] != MAGIC or wrapped_4[6] != 0x11:
    fail("a build whose plugins say API 0x11 must get the 0x11 wrapped asset")
if vpod.wrapped_asset(MAGIC + b"\x0f\x00\x18\x01" + LOAD) is not None:
    fail("a build whose plugins say API 0x18 has no matching asset and must get none")
if vpod.wrapped_asset(None) is not None:
    fail("a build without plugins must get no test plugin")
if vpod.wrapped_asset(b"nope\x00\x00\x11\x01" + LOAD) is not None:
    fail("a file that is not a Rockbox plugin must not select an asset")

# ---- the whole install path, with the cached release zips ----
stock_zip = ZIPS / "rockbox-ipodvideo-4.0.zip"
rockpod_zip = ZIPS / "rockpod-ipodvideo-5g.zip"
if stock_zip.is_file():
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        firmware = vpod.from_rockbox(stock_zip, stage, ".rockbox")
        ipod = zipfile.ZipFile(stock_zip).read(".rockbox/rockbox.ipod")
        if firmware != ipod[vpod.ROCKBOX_HEADER:]:
            fail("the bare firmware is not the rockbox.ipod image without its header")
        apps = stage / "data/podium/disk/.rockbox/rocks/apps"
        installed = apps / "wrapped.rock"
        if not installed.is_file():
            fail("the stock build has plugins, so Wrapped must be installed")
        if installed.read_bytes() != wrapped_4:
            fail("the installed Wrapped is not the asset for this build's API")
        for name in ("iridium.rock", "wireless.rock", "wifi-setup.rock"):
            if (apps / name).exists():
                fail(f"the old opener {name} is still installed")
        for name in ("audio_output.rock", "bluetooth.rock", "wi-fi.rock",
                     "youtube_music.rock", "report_bug.rock"):
            if not (apps / name).is_file():
                fail(f"the Rockbox add-on {name} is missing")
else:
    print("skip: no cached stock Rockbox zip")

if rockpod_zip.is_file():
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        vpod.from_rockbox(rockpod_zip, stage, ".rockbox-rockpod")
        apps = stage / "data/podium/disk/.rockbox-rockpod/rocks/apps"
        if (apps / "wrapped.rock").exists():
            fail("a build with no matching wrapped asset must not get a foreign plugin")
        for name in ("iridium.rock", "wireless.rock", "wifi-setup.rock"):
            if (apps / name).exists():
                fail(f"the old opener {name} is still installed")
        for name in ("audio_output.rock", "bluetooth.rock", "wi-fi.rock",
                     "youtube_music.rock", "report_bug.rock"):
            if not (apps / name).is_file():
                fail(f"a fork with plugins must get the {name} add-on")
        if (apps / "bluetooth.rock").stat().st_size != 56:
            fail("a fork with a different plugin ABI must get the generated hypercall fallback")
        if ((apps / "credits.rock").exists() or (apps / "power_off.rock").exists()
                or (apps / "better_keyboard.rock").exists()):
            fail("native-only add-ons were copied to a fork with a different plugin ABI")
else:
    print("skip: no cached fork Rockbox zip")

print("test-wrapped-install: ok")
