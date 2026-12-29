#!/usr/bin/env python3
"""Install the vPod (iPod software and Rockbox on the Y2) onto a running
Y2 Linux player over its USB network.

Inputs are supplied by the owner and read from the given paths; nothing from
them is stored in this project:
    --ipsw     an iPod Video (5G / 5.5G) firmware file, e.g. iPod_25.1.3.ipsw
    --rockbox  the official Rockbox build for the iPod Video (zip)

What is installed (final paths on the player):
    /usr/bin/podium-conduit, podium-emulator, podium-library, podium-usb,
    podium-update, podium-radio, podium-radio-ctl, podium-port, podium-iap
    /etc/init.d/S90conduit             start the selector instead of the
                                       music-player GUI
    /etc/init.d/S85user-debug          cheap runtime entries (see the script)
    /data/podium/guest/runner-y2       the guest runtime
    /data/podium/guest/osos.bin        the iPod software image (from --ipsw)
    /data/podium/guest/firmware.bin    its firmware partition, 512-byte
                                       sector layout (from --ipsw)
    /data/podium/guest/osos.patches    load-time patches for that image
    /data/podium/rb/rockbox.bin        Rockbox (from --rockbox)
    /data/podium/disk/.rockbox/        Rockbox's files on the vPod drive
    /data/podium/y2_udebug.ko          used by S85user-debug
    /data/podium/kmod/*.ko             USB HID and audio gadget functions

Steps: build a staging tree with that layout, stream it to the player as one
tar archive over SSH, then check every file's SHA-256 on the player. The
player keeps running throughout; the selector restarts at the end.

Usage:
    python3 firmware/install-vpod.py --ipsw iPod_25.1.3.ipsw \\
        --rockbox rockbox-ipodvideo-4.0.zip [--host root@10.42.0.1] \\
        [--key ~/.ssh/y2_ed25519] [--dry-run] [--bundle vpod-update.tar]

--bundle writes the same files as one package instead of installing over
SSH: copy it to the player's microSD card as vpod-update.tar (over MTP or
with a card reader) and restart the player; podium-update installs it and
leaves vpod-update.log on the card.

Exit status is 0 only when every file verified on the player.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import io
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import re
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
POC = HERE / "poc"
sys.path.insert(0, str(POC))
import rockbox_plugins  # noqa: E402  (the radio menu plugins for Rockbox)
import radio_firmware  # noqa: E402  (the owner's radio firmware, checked)
CACHE = HERE / ".cache"
# Our own RepriseOS extensions, Linux payloads and Rockbox add-ons, packed in
# the repository. Every first-install image carries this copy under
# /data/podium/own-extensions so the device works offline and can still fetch
# newer ones from the repository.
OWN_PACKAGES = HERE.parent / "repriseOS-extensions" / "packages"

# Kernel modules this installer stages, by build output name -> player path.
# This is the one authoritative list. build-modules.sh builds these ten and
# usb_f_hid.ko, which nothing in the tree loads yet (docs/MODES.md), so it is
# built but not shipped. Loaders: loop (iridium-desktop:151,
# iridium-vpod:260, iridium-desktop-storage:89, iridium-format-vpod:165),
# uinput (iridium-desktop:438, iridium-pointer.c:133, iridium-testkeys.c:120),
# nls_utf8 and hfsplus (S90conduit:326-327), raw_gadget (podium-usbd:488,
# bridge-session.sh:17), usb_f_uac1 (podium-usb:1278), the usbip trio
# (tools/S91usbip:9-18), y2_udebug (S85user-debug:26).
KMOD = [
    ("loop.ko", "data/podium/kmod/loop.ko"),
    ("nls_utf8.ko", "data/podium/kmod/nls_utf8.ko"),
    ("hfsplus.ko", "data/podium/kmod/hfsplus.ko"),
    ("uinput.ko", "data/podium/kmod/uinput.ko"),
    ("raw_gadget.ko", "data/podium/kmod/raw_gadget.ko"),
    ("usb_f_uac1.ko", "data/podium/kmod/usb_f_uac1.ko"),
    ("y2_udebug.ko", "data/podium/y2_udebug.ko"),
    ("usbip-core.ko", "data/podium/kmod/usbip-core.ko"),
    ("usbip-vudc.ko", "data/podium/kmod/usbip-vudc.ko"),
    ("usbip-host.ko", "data/podium/kmod/usbip-host.ko"),
    ("vhci-hcd.ko", "data/podium/kmod/vhci-hcd.ko"),
]

# Built by build-modules.sh but deliberately not staged: nothing in the tree
# loads usb_f_hid yet (docs/MODES.md), so it is reserved for the accessory HID
# role. The consistency test compares the builder's output against KMOD plus
# this set.
UNSHIPPED = {"usb_f_hid.ko"}

# Built artifacts this installer ships, by source path -> player path, mode.
BUILT = [
    (POC / "podium-conduit", "usr/bin/podium-conduit", 0o755),
    (POC / "podium-reborn", "usr/bin/podium-reborn", 0o755),
    (POC / "podium-ssh", "usr/bin/podium-ssh", 0o755),
    (POC / "podium-emulator", "usr/bin/podium-emulator", 0o755),
    (POC / "podium-btvol", "usr/bin/podium-btvol", 0o755),
    (POC / "podium-library", "usr/bin/podium-library", 0o755),
    (POC / "podium-msc", "usr/bin/podium-msc", 0o755),
    (POC / "podium-usb", "usr/bin/podium-usb", 0o755),
    (POC / "podium-mtp-library", "usr/bin/podium-mtp-library", 0o755),
    (POC / "podium-update", "usr/bin/podium-update", 0o755),
    (POC / "podium-radio", "usr/bin/podium-radio", 0o755),
    (POC / "podium-radio-ctl", "usr/bin/podium-radio-ctl", 0o755),
    (POC / "podium-youtube", "usr/bin/podium-youtube", 0o755),
    (POC / "podium-ytauth", "usr/bin/podium-ytauth", 0o755),
    (POC / "podium-games", "usr/bin/podium-games", 0o755),
    # What Extras and Get More... offer: the click-wheel games (tools/games-catalog)
    # and RepriseOS's own list of games and apps, for a player without a network.
    (POC / "games" / "catalog-clickwheel.tsv", "usr/share/iridium/games/catalog-clickwheel.tsv", 0o644),
    (POC / "games" / "homebrew.json", "usr/share/iridium/games/homebrew.json", 0o644),
    (POC / "podium-wireless", "usr/bin/podium-wireless", 0o755),
    (POC / "podium-wireless-tap.so", "usr/lib/podium-wireless-tap.so", 0o755),
    (POC / "podium-drive", "usr/bin/podium-drive", 0o755),
    (POC / "podium-rbview", "usr/bin/podium-rbview", 0o755),
    (POC / "podium-usbd", "usr/bin/podium-usbd", 0o755),
    (POC / "podium-port", "usr/bin/podium-port", 0o755),
    (POC / "podium-iap", "usr/bin/podium-iap", 0o755),
    (POC / "podium-powerlink", "usr/bin/podium-powerlink", 0o755),
    (POC / "podium-flags", "usr/bin/podium-flags", 0o755),
    (POC / "podium-flagdisk", "usr/bin/podium-flagdisk", 0o755),
    (POC / "podium-thermal", "usr/bin/podium-thermal", 0o755),
    (POC / "podium-charge", "usr/bin/podium-charge", 0o755),
    # Iridium: the desktop launcher, its wheel pointer, self-repair, vPod
    # drive and scripted test keypad
    (POC / "iridium-desktop", "usr/bin/iridium-desktop", 0o755),
    (POC / "iridium-desktop-storage", "usr/bin/iridium-desktop-storage", 0o755),
    (POC / "iridium-pointer", "usr/bin/iridium-pointer", 0o755),
    (POC / "iridium-voice", "usr/bin/iridium-voice", 0o755),
    (POC / "iridium-vpod", "usr/bin/iridium-vpod", 0o755),
    (POC / "iridium-library", "usr/bin/iridium-library", 0o755),
    (POC / "iridium-splash", "usr/bin/iridium-splash", 0o755),
    (POC / "iridium-lowpower", "usr/bin/iridium-lowpower", 0o755),
    (POC / "iridium-repair", "usr/bin/iridium-repair", 0o755),
    (POC / "iridium-testkeys", "usr/bin/iridium-testkeys", 0o755),
    (POC / "iridium-screenshot", "usr/bin/iridium-screenshot", 0o755),
    (POC / "iridium-keychain", "usr/bin/iridium-keychain", 0o755),
    (POC / "iridium-profile", "usr/bin/iridium-profile", 0o755),
    # Developer-only on-the-fly flavour switch (also the hidden Developer >
    # Flavour row); it rewrites the experience contract and onboarding markers.
    (POC / "iridium-flavour", "usr/bin/iridium-flavour", 0o755),
    # Known-good iPod_Control/Device/Preferences; iridium-profile seeds it when
    # the file is missing, empty or all zeros (RepriseOS then asks for the
    # language at every start).
    (POC / "Preferences.seed", "usr/share/iridium/Preferences.seed", 0o644),
    (POC / "iridium-time-sync", "usr/bin/iridium-time-sync", 0o755),
    (POC / "iridium-ctld", "usr/bin/iridium-ctld", 0o755),
    (POC / "iridium-uevent-wait", "usr/bin/iridium-uevent-wait", 0o755),
    (POC / "iridium-vncd", "usr/bin/iridium-vncd", 0o755),
    (POC / "iridium-youtube", "usr/bin/iridium-youtube", 0o755),
    (POC / "iridium-youtube-ctl", "usr/bin/iridium-youtube-ctl", 0o755),
    (POC / "iridium-tweaks", "usr/bin/iridium-tweaks", 0o755),
    (POC / "iridium-rbroot", "usr/bin/iridium-rbroot", 0o755),
    (POC / "iridium-rbupdate", "usr/bin/iridium-rbupdate", 0o755),
    (POC / "iridium-rbensure", "usr/bin/iridium-rbensure", 0o755),
    (POC / "iridium-rockbox-addons", "usr/bin/iridium-rockbox-addons", 0o755),
    (POC / "iridium-colourway", "usr/bin/iridium-colourway", 0o755),
    (POC / "iridium-fetch", "usr/bin/iridium-fetch", 0o755),
    # One installer for games, apps and extensions (Extras in RepriseOS and
    # Iridium's own menus both call it).
    (POC / "iridium-install", "usr/bin/iridium-install", 0o755),
    (POC / "iridium-extension-catalog", "usr/bin/iridium-extension-catalog", 0o755),
    (POC / "iridium-reprise-update", "usr/bin/iridium-reprise-update", 0o755),
    (POC / "iridium-reprise-update.sh", "usr/bin/iridium-reprise-update.sh", 0o755),
    (POC / "iridium-reprise-sync", "usr/bin/iridium-reprise-sync", 0o755),
    # Apps & Software > RepriseOS extensions runs it, and the row only shows
    # when it is installed: without it Extras > Extensions requests never run.
    (POC / "iridium-reprise-extensions", "usr/bin/iridium-reprise-extensions", 0o755),
    (POC / "iridium-format-vpod", "usr/bin/iridium-format-vpod", 0o755),
    (POC / "mkfs.fat", "usr/bin/mkfs.fat", 0o755),
    # Tools > Install iPod software: an IPSW copied to the SD card
    (POC / "iridium-ipsw", "usr/bin/iridium-ipsw", 0o755),
    (POC / "iridium-ipsw-install", "usr/bin/iridium-ipsw-install", 0o755),
    (POC / "iridium-fatmove", "usr/bin/iridium-fatmove", 0o755),
    (POC / "iridium-fatlabel", "usr/bin/iridium-fatlabel", 0o755),
    (POC / "reprise-assemble", "usr/bin/reprise-assemble", 0o755),
    (POC / "iridium-sd-readme", "usr/bin/iridium-sd-readme", 0o755),
    (POC / "iridium-split", "usr/bin/iridium-split", 0o755),
    (POC / "bridge-session.sh", "usr/share/podium/bridge-session.sh", 0o755),
    (POC / "S02iridium-split", "etc/init.d/S02iridium-split", 0o755),
    (POC / "S01iridium-splash", "etc/init.d/S01iridium-splash", 0o755),
    (POC / "S90conduit", "etc/init.d/S90conduit", 0o755),
    (POC / "S51podium-flags", "etc/init.d/S51podium-flags", 0o755),
    (POC / "S85user-debug", "etc/init.d/S85user-debug", 0o755),
    (CACHE / "poc" / "runner-y2", "data/podium/guest/runner-y2", 0o755),
    # USB/IP: the daemon and client the S91usbip unit starts (build-usbip.sh),
    # and the boot unit itself, so a flash package carries the whole link.
    (CACHE / "usbip-build" / "out" / "usbip", "usr/sbin/usbip", 0o755),
    (CACHE / "usbip-build" / "out" / "usbipd", "usr/sbin/usbipd", 0o755),
    (HERE.parent / "tools" / "S91usbip", "etc/init.d/S91usbip", 0o755),
    (POC / "patches" / "ipod-video-1.3.patches", "data/podium/guest/osos.patches", 0o644),
    # podium-drive check marks the HFS+ volume clean after an unejected pull.
    (CACHE / "hfsprogs-build" / "out" / "fsck.hfsplus", "usr/sbin/fsck.hfsplus", 0o755),
    # "Erase for Mac" makes the volume on the player, so the formatter the Mac
    # itself uses ships with the image; without it the Mac erase row is hidden.
    (CACHE / "hfsprogs-build" / "out" / "mkfs.hfsplus", "usr/sbin/mkfs.hfsplus", 0o755),
]
if (POC / "iridium-panel").exists():
    BUILT.append((POC / "iridium-panel", "usr/bin/iridium-panel", 0o755))
BUILT += [(CACHE / "kmod" / name, dest, 0o644) for name, dest in KMOD]

# Staged when present, skipped otherwise.
OPTIONAL = [
    # fuse + overlay never load on this kernel (backing_file_*/exportfs_* are
    # not built in), so a package does not require them; stage them only when
    # a caller has a matching build to try.
    (CACHE / "kmod" / "fuse.ko", "data/podium/kmod/fuse.ko", 0o644),
    (CACHE / "kmod" / "overlay.ko", "data/podium/kmod/overlay.ko", 0o644),
    # The ARM build of yt-dlp that podium-youtube drives
    # (poc/fetch-youtube-tools.sh puts it in the cache). It lives under
    # data/podium so the flash seed installs it on first boot;
    # podium-youtube also checks /data/bin for a hand-installed copy.
    (CACHE / "media-tools" / "yt-dlp", "data/podium/bin/yt-dlp", 0o755),
    # The host video decoder helper the Classic guest's Videos menu runs
    # (firmware/poc/podium-video.c, built against the device's FFmpeg libs).
    # It lives under data/podium so the flash seed installs it on first boot.
    (CACHE / "video" / "podium-video", "data/podium/bin/podium-video", 0o755),
]


def staged_files() -> list[tuple[Path, str, int]]:
    """Every file to stage: BUILT, plus each OPTIONAL entry that exists."""
    files = BUILT + [entry for entry in OPTIONAL if entry[0].exists()]
    if OWN_PACKAGES.is_dir():
        for src in sorted(OWN_PACKAGES.rglob("*")):
            if not src.is_file():
                continue
            rel = src.relative_to(OWN_PACKAGES).as_posix()
            mode = 0o755 if src.suffix == ".rock" else 0o644
            files.append((src, f"data/podium/own-extensions/{rel}", mode))
    ident = HERE / "guest" / "classic-2.0.5" / "identity"
    for name, rel in (("real-identity.env", "data/podium/real-identity"),
                      ("SysInfo", "data/podium/real/SysInfo"),
                      ("SysInfoExtended", "data/podium/real/SysInfoExtended")):
        if (ident / name).is_file():
            files.append((ident / name, rel, 0o644))
    # Since 2026.12 yt-dlp's ARM release is a PyInstaller onedir bundle: the
    # executable needs its _internal folder beside it, or it fails to start.
    ytdlp_internal = CACHE / "media-tools" / "yt-dlp_internal"
    if ytdlp_internal.is_dir():
        for src in sorted(ytdlp_internal.rglob("*")):
            if src.is_file():
                mode = 0o755 if src.stat().st_mode & 0o111 else 0o644
                rel = "data/podium/bin/_internal/" + src.relative_to(ytdlp_internal).as_posix()
                files.append((src, rel, mode))
    return files


def detect_ipsw_identity(part: bytes | bytearray) -> str:
    """Return 'video55' if the firmware partition comes from a 2048-byte-header
    5.5G layout (either unconverted at offset+0x800 or shifted +0x600 by
    make-firmware-bin.convert() so vectors sit at offset+0x200 with
    offset % 0x800 == 0x600), else 'video'."""
    tool = load_firmware_tool()
    entry = next((e for e in tool.directory(part) if part[e + 4:e + 8] == b"soso"), None)
    if entry is None:
        return "video"
    offset = tool.le32(part, entry + 12)
    if tool.has_vectors(part, offset + 0x800):
        return "video55"
    if (offset % 0x800) == 0x600 and tool.has_vectors(part, offset + 0x200):
        return "video55"
    return "video"


def stage_from_seed(stage: Path, seed_dir: Path) -> None:
    """Copy guest firmware, Rockbox builds, and radio firmware from a seed directory.

    Used when packaging on top of a pre-extracted release seed instead of raw
    --ipsw / --rockbox archives. Never copies host-built binaries from BUILT
    so freshly compiled binaries in POC / CACHE always take precedence."""
    for rel in ("guest/osos.bin", "guest/firmware.bin"):
        src = seed_dir / rel
        if not src.is_file():
            raise SystemExit(f"seed missing {src}")
        put(stage, f"data/podium/{rel}", src.read_bytes(), 0o644)
    ident_src = seed_dir / "guest/identity"
    if ident_src.is_file():
        ident = ident_src.read_text().strip() or "classic65"
    else:
        ident = detect_ipsw_identity((seed_dir / "guest/firmware.bin").read_bytes())
    put(stage, "data/podium/guest/identity", f"{ident}\n".encode(), 0o644)
    rb_dir = seed_dir / "rb"
    if not (rb_dir / "rockbox.bin").is_file():
        raise SystemExit(f"seed missing {rb_dir / 'rockbox.bin'}")
    for p in sorted(rb_dir.rglob("*")):
        if p.is_file():
            put(stage, f"data/podium/rb/{p.relative_to(rb_dir).as_posix()}", p.read_bytes(), 0o644)
    disk_dir = seed_dir / "disk"
    if disk_dir.is_dir():
        for p in sorted(disk_dir.rglob("*")):
            if p.is_file():
                put(stage, f"data/podium/disk/{p.relative_to(disk_dir).as_posix()}", p.read_bytes(), 0o644)
    radio_dir = seed_dir / "radiofw"
    if radio_dir.is_dir():
        for p in sorted(radio_dir.rglob("*")):
            if p.is_file():
                put(stage, f"data/podium/radiofw/{p.relative_to(radio_dir).as_posix()}", p.read_bytes(), 0o644)

OSOS_HEADER = {0x800: "5.5G (2048-byte sectors)", 0x200: "5G (512-byte sectors)"}
ROCKBOX_HEADER = 8          # rockbox.ipod: 4-byte checksum + 4-byte model tag
ROCKBOX_MODEL = b"ipvd"     # the iPod Video's model tag
# What each model adds to the checksum over its body, per model tag.
ROCKBOX_MODEL_NUMBER = {b"ipvd": 5, b"ip6g": 71}
# Test plugins for the vPod drive, one per Rockbox plugin API version
# (firmware/.cache/wrapped/wrapped-*.rock). Rockbox Wrapped is installed into
# a build's folder so a host can try installing an iPod Rockbox plugin over USB
# and see it in the running firmware; the build's own plugins say which API it
# must be built for. The cache is a build input, not source: without it the
# install still works, just with no test plugin.
WRAPPED_DIR = POC.parent / ".cache" / "wrapped"


def load_firmware_tool():
    """Import poc/make-firmware-bin.py (the 512-byte layout conversion)."""
    spec = importlib.util.spec_from_file_location("make_firmware_bin", POC / "make-firmware-bin.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def from_ipsw(path: Path) -> tuple[bytes, bytes]:
    """Return (osos image, firmware partition in 512-byte layout).

    The IPSW is a zip holding the raw firmware partition (Firmware-*). Its
    "!ATA" image directory names the iPod software image "soso" (byte
    reversed); the image follows its header at the entry's offset, and its
    length is the entry's length. The header is 0x800 bytes on a 5.5G
    partition and 0x200 on a 5G one; the image starts with ARM vectors."""
    with zipfile.ZipFile(path) as z:
        names = [n for n in z.namelist() if Path(n).name.startswith("Firmware-")]
        if len(names) != 1:
            raise SystemExit(f"{path}: expected one Firmware-* file, found {names}")
        part = bytearray(z.read(names[0]))
    tool = load_firmware_tool()
    entry = next((e for e in tool.directory(part) if part[e + 4:e + 8] == b"soso"), None)
    if entry is None:
        raise SystemExit(f"{path}: no iPod software image in the firmware partition")
    offset, length = tool.le32(part, entry + 12), tool.le32(part, entry + 16)
    for header in OSOS_HEADER:
        if tool.has_vectors(part, offset + header):
            osos = bytes(part[offset + header:offset + header + length])
            break
    else:
        raise SystemExit(f"{path}: the iPod software image does not start with ARM vectors"
                         " (an encrypted Classic firmware cannot be used)")
    tool.convert(part)
    return osos, bytes(part)


def wrapped_asset(reference: bytes | None) -> bytes | None:
    """Return the Rockbox Wrapped test plugin built for the plugin API of the
    build's own plugins, or None when no asset matches.

    A ".rock" starts with a header the loader compares against the build's
    own: the magic, the target id and plugin API version (one word), and the
    load address. A plugin for another target, API or load address does not
    link, so the first 12 bytes must match a plugin of the build (the same
    fields rockbox_plugins.header_of() takes) - not merely a file name.
    Inputs: the bytes of one of the build's own plugins, or None for a build
    without plugins. No side effects."""
    if not reference or len(reference) < 12:
        return None
    header = reference[:12]            # magic, target+API word, load address
    for candidate in sorted(WRAPPED_DIR.glob("wrapped-*.rock")):
        data = candidate.read_bytes()
        if len(data) >= 12 and data[:12] == header:
            return data
    return None


# Our native Rockbox 4.0 (ipod6g ABI) add-ons. A build with the same plugin
# header gets the native plugin; other ABIs get the tiny hypercall plugin
# that opens the same host page (Bluetooth, Wi-Fi, Audio Output, YouTube
# Music). Credits and Power Off have no fallback page.
# Get Themes (themes.rock and the theme catalogue) is shelved on 26 Dec 2026:
# it is not packaged, not listed and not staged on the player.
ROCKBOX_NATIVE_ADDONS = ("wi-fi.rock", "bluetooth.rock", "youtube_music.rock",
                         "credits.rock", "power_off.rock", "report_bug.rock",
                         "better_keyboard.rock", "fm_radio.rock", "usb_connect.rock")
ROCKBOX_GENERATED_FALLBACK = {"bluetooth.rock": 1, "wi-fi.rock": 2,
                              "youtube_music.rock": 5, "report_bug.rock": 6}


# Y2 colourway icons built by tools/y2-colourways from transparent front
# renders (firmware/y2-colourways). The picker and volume icons read
# /usr/share/iridium/y2-colourways/<name>/Y2.ico and Y2.icns.
Y2_COLOURS_SRC = Path(__file__).resolve().parent / "y2-colourways"


def stage_y2_colourways(stage: Path) -> None:
    """Copy generated Y2 colourway icons to /usr/share/iridium/y2-colourways."""
    catalog = Y2_COLOURS_SRC / "catalog.tsv"
    if not catalog.is_file():
        return
    dest = "usr/share/iridium/y2-colourways"
    put(stage, f"{dest}/catalog.tsv", catalog.read_bytes(), 0o644)
    for line in catalog.read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        cols = line.split("\t")
        if len(cols) < 5:
            continue
        name, _, _, ico, icns = cols[:5]
        ico_path = Y2_COLOURS_SRC / ico
        icns_path = Y2_COLOURS_SRC / icns
        picker = Y2_COLOURS_SRC / f"{name}.bin"
        if ico_path.is_file():
            put(stage, f"{dest}/{name}/Y2.ico", ico_path.read_bytes(), 0o644)
        if icns_path.is_file():
            put(stage, f"{dest}/{name}/Y2.icns", icns_path.read_bytes(), 0o644)
        if picker.is_file():
            put(stage, f"{dest}/{name}/picker.bin", picker.read_bytes(), 0o644)


def stage_rockbox_addons(stage: Path, folder: str, reference: bytes | None) -> None:
    """Put our bespoke Rockbox add-ons in one build's rocks/apps folder.

    Native add-ons load only when the build's plugin header matches the
    Rockbox 4.0 ABI they were built for. Other builds/forks get generated
    hypercall plugins carrying their own plugin header for the same host
    pages, plus Audio Output. ``reference`` is any plugin from the build (its header is the
    build's ABI)."""
    if not reference:
        return
    try:
        ref = rockbox_plugins.header_of(reference)
    except ValueError:
        return
    installed: set[str] = set()
    for name in ROCKBOX_NATIVE_ADDONS:
        # The packed copies in the repository, not rockbox-plugins/build: that
        # folder is a local compile output, so a clean checkout has none and
        # its packages lost Credits and Power Off.
        src = OWN_PACKAGES / "rockbox" / name
        if src.is_file():
            built = src.read_bytes()
            try:
                if rockbox_plugins.header_of(built) == ref:
                    put(stage, f"data/podium/disk/{folder}/rocks/apps/{name}", built, 0o644)
                    installed.add(name)
                    continue
            except ValueError:
                pass
        page = ROCKBOX_GENERATED_FALLBACK.get(name)
        if page is not None:
            put(stage, f"data/podium/disk/{folder}/rocks/apps/{name}",
                rockbox_plugins.build(reference, page), 0o644)
            installed.add(name)
    for name, page in rockbox_plugins.PLUGINS.items():
        if name in installed:
            continue
        put(stage, f"data/podium/disk/{folder}/rocks/apps/{name}",
            rockbox_plugins.build(reference, page), 0o644)


def check_one_build(path: Path, z: zipfile.ZipFile, ipod: bytes) -> None:
    """Stop when a Rockbox zip holds files of more than one build.

    A codec only works with the firmware it was built with. Rockbox compares
    interface numbers, and two builds can share those, so a mixed folder
    starts, shows its menus and then skips every song without a message.
    rockbox-info.txt is written with the build: it names the version, which
    the firmware also carries, and the size of rockbox.ipod. The header holds
    the sum of the body's bytes plus the model's number. iridium-rbensure
    makes the same check on the player, without the sum.
    """
    body = ipod[ROCKBOX_HEADER:]
    want = (sum(body) + ROCKBOX_MODEL_NUMBER[ipod[4:8]]) & 0xFFFFFFFF
    if int.from_bytes(ipod[:4], "big") != want:
        raise SystemExit(f"{path}: rockbox.ipod is damaged (its checksum is wrong)")
    if ".rockbox/rockbox-info.txt" not in z.namelist():
        raise SystemExit(f"{path}: no rockbox-info.txt, so nothing says which build its codecs belong to")
    info = z.read(".rockbox/rockbox-info.txt").decode("ascii", "replace")
    version = re.search(r"^Version: *(\S+)", info, re.M)
    size = re.search(r"^Binary size: *(\d+)", info, re.M)
    if (not version or version[1].encode() not in body
            or not size or int(size[1]) != len(ipod)):
        raise SystemExit(f"{path}: rockbox.ipod is not from the build in rockbox-info.txt "
                         f"({version[1] if version else 'no version'}); its codecs would skip every song")


def from_rockbox(path: Path, stage: Path, folder: str = ".rockbox",
                 model: bytes = ROCKBOX_MODEL) -> bytes:
    """Unpack the Rockbox zip's .rockbox folder into the staged vPod drive as
    folder (always ".rockbox": every build keeps its files in the folder its
    own firmware expects, and only the active build is on the visible drive)
    and return the bare firmware (rockbox.ipod without its 8-byte header).

    ``model`` is the four-byte tag the build must carry: ``ipvd`` for the
    iPod Video, ``ip6g`` for the Classic 6G. It is the guest's own model byte,
    not a preference, so a build for one machine is never placed on the other.

    Also adds the radio menu plugins (built with this build's own plugin
    header) and Rockbox Wrapped when an asset for this build's plugin API is
    cached, so a host has a test plugin to install over USB.
    """
    with zipfile.ZipFile(path) as z:
        ipod = z.read(".rockbox/rockbox.ipod")
        if ipod[4:8] != model:
            raise SystemExit(f"{path}: Rockbox build for {ipod[4:8]!r}, not {model!r}")
        check_one_build(path, z, ipod)
        for info in z.infolist():
            if not info.filename.startswith(".rockbox/") or info.is_dir():
                continue
            target = stage / "data/podium/disk" / folder / info.filename[len(".rockbox/"):]
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(z.read(info))
        # Plugins that open the Linux radio menus and add-on pages
        # (Plugins > Applications), with the header of a plugin of this same
        # build. Native add-ons are copied only when the build's plugin ABI
        # matches; other forks get generated hypercall plugins for the same
        # host pages. Builds without a plugin loader (PodBox 26.12.19) get
        # none of these; their owner reaches the Quick Menu with Menu + Select.
        reference = next((z.read(i) for i in z.infolist()
                          if i.filename.startswith(".rockbox/rocks/apps/") and i.filename.endswith(".rock")), None)
        stage_rockbox_addons(stage, folder, reference)
        # RockPod ships Themify_2 but no config/default-config, so a fresh
        # folder boots stock Rockbox. Select that bundled theme when the build
        # has no config of its own; a build with config or default-config is
        # left alone.
        disk = stage / "data/podium/disk" / folder
        theme = disk / "themes/Themify_2.cfg"
        if (theme.is_file() and not (disk / "config.cfg").exists()
                and not (disk / "default-config.cfg").exists()):
            put(stage, f"data/podium/disk/{folder}/config.cfg", theme.read_bytes(), 0o644)
        wrapped = wrapped_asset(reference)
        if wrapped:
            put(stage, f"data/podium/disk/{folder}/rocks/apps/wrapped.rock", wrapped, 0o644)
    return ipod[ROCKBOX_HEADER:]


BUILD_ID = re.compile(r"^[a-z0-9-]{1,32}$")


def parse_rockbox_build(text: str) -> tuple[str, Path, str, str]:
    """Parse --rockbox-build ID=ZIP[=LABEL[|DESCRIPTION[|URL]]] into (id, zip,
    label file text, URL). The player updates the build from URL (Settings >
    Software Update); a build without one shows no update row. The id names
    /data/podium/rb/<id>/ (binary, label and .rockbox template), so it is
    letters, digits and '-' only."""
    parts = text.split("=", 2)
    if len(parts) < 2 or not BUILD_ID.match(parts[0]):
        raise SystemExit(f"--rockbox-build {text}: expected ID=ZIP[=LABEL], ID of a-z 0-9 -")
    label = parts[2] if len(parts) == 3 else parts[0]
    name, detail, url = (label.split("|", 2) + ["", ""])[:3]
    if url and not url.startswith("https://"):
        raise SystemExit(f"--rockbox-build {text}: the update address must be https")
    return parts[0], Path(parts[1]), f"{name}\n{detail or 'ROCKBOX BUILD'}\n", url


def stage_rockbox_builds(stage: Path, builds: list[str]) -> None:
    """Stage other Rockbox builds beside the stock one: the firmware, the
    selector's label and the complete .rockbox template in
    data/podium/rb/<id>/. Only the selected build is installed as .rockbox on
    the visible vPod drive, so the other builds never add extra .rockbox-*
    folders there."""
    for text in builds or []:
        ident, zpath, label, url = parse_rockbox_build(text)
        with tempfile.TemporaryDirectory() as tmp:
            build_stage = Path(tmp)
            binary = from_rockbox(zpath, build_stage, ".rockbox")
            root = build_stage / "data/podium/disk/.rockbox"
            for src in sorted(root.rglob("*")):
                if src.is_file():
                    put(stage, f"data/podium/rb/{ident}/.rockbox/{src.relative_to(root).as_posix()}",
                        src.read_bytes(), 0o644)
        put(stage, f"data/podium/rb/{ident}/rockbox.bin", binary, 0o644)
        put(stage, f"data/podium/rb/{ident}/label", label.encode(), 0o644)
        if url:
            put(stage, f"data/podium/rb/{ident}/url", f"{url}\n".encode(), 0o644)


def put(stage: Path, rel: str, data: bytes, mode: int) -> None:
    """Write data at stage/rel with the given permissions."""
    p = stage / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)
    p.chmod(mode)


def stage_owner_key(stage: Path, private_key: str) -> None:
    """Stage the owner's SSH public key (private_key + ".pub") as
    usr/share/podium/owner_key.pub. S90conduit installs it on the player when
    the data partition has no authorized key, without which this Y2Linux does
    not start its SSH server. Only a single public-key line is accepted, so a
    private key can never end up in a package."""
    pub = Path(os.path.expanduser(private_key) + ".pub")
    if not pub.exists():
        print(f"note: no {pub}; the package carries no owner key")
        return
    line = pub.read_text().strip()
    if "\n" in line or "PRIVATE" in line or not line.startswith(("ssh-ed25519 ", "ssh-rsa ", "ecdsa-sha2-")):
        raise SystemExit(f"{pub}: not a single SSH public key line")
    put(stage, "usr/share/podium/owner_key.pub", (line + "\n").encode(), 0o644)


def stage_radio_firmware(stage: Path, source) -> None:
    """Stage the reviewed radio firmware for Wi-Fi, Bluetooth and FM.

    ``source`` is either the owner's stock ``system.img`` (extracted here) or
    a directory already holding the reviewed files and ``SHA256SUMS`` (the
    build cache). The destination is ``data/podium/radiofw``; S90conduit
    installs it with Y2Linux's installer on the player at the next start, so
    a flashed player never needs ``system.img`` copied to it afterwards.
    Nothing is staged when ``source`` is None. Every digest is checked before
    a file is copied; a missing or altered file stops the build."""
    if not source:
        return
    src = Path(source)
    dest = stage / "data/podium/radiofw"
    if src.is_dir():
        expected = {**radio_firmware.EXPECTED, **radio_firmware.DEFAULTS}
        for name, _ in expected.items():
            p = src / name
            if not p.is_file():
                raise SystemExit(f"radio firmware: {p} is missing")
        for name, spec in expected.items():
            digest = spec[1] if isinstance(spec, tuple) else spec
            got = sha256(src / name)
            if got != digest:
                raise SystemExit(f"radio firmware: {src / name} changed (sha256 {got})")
        for p in sorted(src.iterdir()):
            if p.is_file() and p.name != ".DS_Store":
                put(stage, f"data/podium/radiofw/{p.name}", p.read_bytes(), 0o644)
        return
    radio_firmware.extract(src, dest)


def sha256(p: Path) -> str:
    """SHA-256 of a file, as hex."""
    return hashlib.sha256(p.read_bytes()).hexdigest()


def ssh(args, cmd: str, data: bytes | None = None) -> subprocess.CompletedProcess:
    """Run cmd on the player, optionally feeding data on stdin."""
    return subprocess.run(["ssh", "-o", "ConnectTimeout=10", "-o", "BatchMode=yes",
                           "-i", os.path.expanduser(args.key), args.host, cmd],
                          input=data, capture_output=True)


def main() -> int:
    """Build the staging tree, install it and verify it on the player."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--ipsw", type=Path)
    ap.add_argument("--rockbox", type=Path)
    ap.add_argument("--seed-dir", type=Path, help="pre-extracted podium seed directory (replaces --ipsw/--rockbox)")
    ap.add_argument("--rockbox-build", action="append", metavar="ID=ZIP[=LABEL|DESCRIPTION]",
                    help="another Rockbox build for the selector (repeatable)")
    ap.add_argument("--host", default="root@10.42.0.1")
    ap.add_argument("--key", default="~/.ssh/y2_ed25519")
    ap.add_argument("--dry-run", action="store_true", help="build and list, do not install")
    ap.add_argument("--bundle", type=Path, help="write an update package for the microSD card instead")
    ap.add_argument("--radio-firmware", type=Path, metavar="SYSTEM_IMG_OR_DIR",
                    help="the stock Innioasis system.img, or a directory of reviewed radio "
                         "files with SHA256SUMS; defaults to firmware/.cache/radiofw")
    ap.add_argument("--youtube-oauth", type=Path, metavar="JSON",
                    help="owner OAuth 2.0 TV/Limited-Input client JSON staged at data/podium/youtube-oauth.json")
    args = ap.parse_args()
    if not args.seed_dir and (not args.ipsw or not args.rockbox):
        ap.error("pass either --seed-dir or both --ipsw and --rockbox")

    missing = [str(src) for src, _, _ in BUILT if not src.exists()]
    if missing:
        raise SystemExit("not built yet: " + ", ".join(missing))

    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        if args.seed_dir:
            stage_from_seed(stage, args.seed_dir)
        else:
            osos, firmware = from_ipsw(args.ipsw)
            put(stage, "data/podium/guest/osos.bin", osos, 0o644)
            put(stage, "data/podium/guest/firmware.bin", firmware, 0o644)
            put(stage, "data/podium/guest/identity", f"{detect_ipsw_identity(firmware)}\n".encode(), 0o644)
            put(stage, "data/podium/rb/rockbox.bin", from_rockbox(args.rockbox, stage), 0o644)
            # Keep the stock build's folder as a template too: switching back
            # to it replaces .rockbox without depending on the drive's copy.
            stock = stage / "data/podium/disk/.rockbox"
            if stock.is_dir():
                for src in sorted(stock.rglob("*")):
                    if src.is_file():
                        put(stage, f"data/podium/rb/.rockbox/{src.relative_to(stock).as_posix()}",
                            src.read_bytes(), 0o644)
        stage_rockbox_builds(stage, args.rockbox_build)
        stage_y2_colourways(stage)
        for src, rel, mode in staged_files():
            put(stage, rel, src.read_bytes(), mode)
        stage_owner_key(stage, args.key)
        radio_source = args.radio_firmware
        if radio_source is None and (Path(__file__).resolve().parent / ".cache" / "radiofw").is_dir():
            radio_source = Path(__file__).resolve().parent / ".cache" / "radiofw"
        if radio_source is None and args.seed_dir and (args.seed_dir / "radiofw").is_dir():
            radio_source = args.seed_dir / "radiofw"
        if radio_source is None:
            raise SystemExit("radio firmware is required: pass --radio-firmware or populate "
                             f"{Path(__file__).resolve().parent / '.cache' / 'radiofw'}")
        stage_radio_firmware(stage, radio_source)
        if args.youtube_oauth:
            put(stage, "data/podium/youtube-oauth.json", args.youtube_oauth.read_bytes(), 0o600)

        files = sorted(p for p in stage.rglob("*") if p.is_file())
        sums = "".join(f"{sha256(p)}  /{p.relative_to(stage)}\n" for p in files)
        total = sum(p.stat().st_size for p in files)
        print(f"staged {len(files)} files, {total / 1e6:.1f} MB")
        if args.dry_run:
            print(sums, end="")
            return 0
        if args.bundle:
            # The checksum list travels inside the package; podium-update
            # checks every file against it before it changes anything.
            (stage / "SHA256SUMS").write_text(sums)
            with tarfile.open(args.bundle, mode="w") as tar:
                tar.add(stage, arcname=".")
            print(f"wrote {args.bundle} ({args.bundle.stat().st_size / 1e6:.1f} MB): copy it to the"
                  " microSD card as vpod-update.tar and restart the player")
            return 0

        # One archive, one SSH session. The selector is stopped first so no
        # running binary is replaced under a live process.
        archive = io.BytesIO()
        with tarfile.open(fileobj=archive, mode="w") as tar:
            tar.add(stage, arcname=".")
        r = ssh(args, "/etc/init.d/S90conduit stop >/dev/null 2>&1; "
                      "for p in /proc/[0-9]*; do case \"$(cat $p/comm 2>/dev/null)\" in "
                      "podium-*|runner-y2) kill -9 ${p#/proc/};; esac; done; "
                      "tar -C / -xf - && sync", archive.getvalue())
        if r.returncode != 0:
            raise SystemExit("copy failed: " + r.stderr.decode(errors="replace"))
        r = ssh(args, "sha256sum -c -", sums.encode())
        bad = [l for l in r.stdout.decode().splitlines() if not l.endswith(": OK")]
        if r.returncode != 0 or bad:
            print("\n".join(bad) or r.stderr.decode(errors="replace"))
            raise SystemExit("verification failed on the player")
        print(f"verified {len(files)} files on the player")
        # S90 starts by checking the overlay snapshot and would restore the
        # previous binaries if the manifest still described them. Refresh the
        # snapshot after every direct install; otherwise the new files exist
        # for one moment and are then replaced by the old ones on start.
        r = ssh(args, "/usr/bin/iridium-repair snapshot")
        if r.returncode != 0:
            raise SystemExit("could not refresh the Iridium overlay snapshot: "
                             + r.stderr.decode(errors="replace"))
        print("refreshed the Iridium overlay snapshot")
        ssh(args, "/etc/init.d/S85user-debug start; /etc/init.d/S90conduit start >/dev/null 2>&1")
        print("selector started")
    return 0


if __name__ == "__main__":
    sys.exit(main())
