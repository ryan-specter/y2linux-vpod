#!/usr/bin/env python3
"""Install the vPod (iPod software and Rockbox on the Y2) onto a running
Y2 Linux player over its USB network.

Inputs are supplied by the owner and read from the given paths; nothing from
them is stored in this project:
    --ipsw     an iPod Video (5G / 5.5G) firmware file, e.g. iPod_25.1.3.ipsw
    --rockbox  the official Rockbox build for the iPod Video (zip)

What is installed (final paths on the player):
    /usr/bin/podium-conduit, podium-emulator, podium-library, podium-usb,
    podium-update, podium-radio, podium-radio-ctl, podium-youtube
    /data/bin/yt-dlp                   when fetched into the build cache
                                       (poc/fetch-youtube-tools.sh)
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
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
POC = HERE / "poc"
sys.path.insert(0, str(POC))
import rockbox_plugins  # noqa: E402  (the radio menu plugins for Rockbox)
import radio_firmware  # noqa: E402  (the owner's radio firmware, checked)
CACHE = HERE / ".cache"

# Built artifacts this installer ships, by source path -> player path, mode.
BUILT = [
    (POC / "podium-conduit", "usr/bin/podium-conduit", 0o755),
    (POC / "podium-emulator", "usr/bin/podium-emulator", 0o755),
    (POC / "podium-library", "usr/bin/podium-library", 0o755),
    (POC / "podium-usb", "usr/bin/podium-usb", 0o755),
    (POC / "podium-update", "usr/bin/podium-update", 0o755),
    (POC / "podium-radio", "usr/bin/podium-radio", 0o755),
    (POC / "podium-radio-ctl", "usr/bin/podium-radio-ctl", 0o755),
    (POC / "podium-drive", "usr/bin/podium-drive", 0o755),
    (POC / "podium-usbd", "usr/bin/podium-usbd", 0o755),
    # YouTube and YouTube Music downloads into the library (docs/YOUTUBE.md)
    (POC / "podium-youtube", "usr/bin/podium-youtube", 0o755),
    # Click-wheel game bundles for the layouts the models scan (docs/GAMES.md)
    (POC / "podium-games", "usr/bin/podium-games", 0o755),
    # Extras > Notes > Bluetooth & Wi-Fi: reading it opens the radio menu
    (POC / "notes" / "Bluetooth & Wi-Fi.txt", "data/podium/disk/Notes/Bluetooth & Wi-Fi.txt", 0o644),
    (POC / "S90conduit", "etc/init.d/S90conduit", 0o755),
    (POC / "S85user-debug", "etc/init.d/S85user-debug", 0o755),
    (CACHE / "poc" / "runner-y2", "data/podium/guest/runner-y2", 0o755),
    (POC / "patches" / "ipod-video-1.3.patches", "data/podium/guest/osos.patches", 0o644),
    (CACHE / "kmod" / "y2_udebug.ko", "data/podium/y2_udebug.ko", 0o644),
    (CACHE / "kmod" / "usb_f_hid.ko", "data/podium/kmod/usb_f_hid.ko", 0o644),
    (CACHE / "kmod" / "usb_f_uac1.ko", "data/podium/kmod/usb_f_uac1.ko", 0o644),
    # raw gadget: the guest's own USB controller on the real port (usb_bridge.c)
    (CACHE / "kmod" / "raw_gadget.ko", "data/podium/kmod/raw_gadget.ko", 0o644),
]

# Staged when present, skipped otherwise: the ARM build of yt-dlp that
# podium-youtube drives (poc/fetch-youtube-tools.sh puts it in the cache).
OPTIONAL = [
    (CACHE / "media-tools" / "yt-dlp", "data/bin/yt-dlp", 0o755),
]


def staged_files() -> list[tuple[Path, str, int]]:
    """Every file to stage: BUILT, plus each OPTIONAL entry that exists."""
    return BUILT + [entry for entry in OPTIONAL if entry[0].exists()]

OSOS_HEADER = {0x800: "5.5G (2048-byte sectors)", 0x200: "5G (512-byte sectors)"}
ROCKBOX_HEADER = 8          # rockbox.ipod: 4-byte checksum + 4-byte model tag
ROCKBOX_MODEL = b"ipvd"     # the iPod Video's model tag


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


def from_rockbox(path: Path, stage: Path) -> bytes:
    """Unpack the Rockbox zip's .rockbox folder into the staged vPod drive and
    return the bare firmware (rockbox.ipod without its 8-byte header)."""
    with zipfile.ZipFile(path) as z:
        ipod = z.read(".rockbox/rockbox.ipod")
        if ipod[4:8] != ROCKBOX_MODEL:
            raise SystemExit(f"{path}: not a Rockbox build for the iPod Video")
        for info in z.infolist():
            if not info.filename.startswith(".rockbox/") or info.is_dir():
                continue
            target = stage / "data/podium/disk" / info.filename
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(z.read(info))
        # Plugins that open the Linux radio menus (Plugins > Applications),
        # with the header of a plugin of this same build.
        reference = next(z.read(i) for i in z.infolist()
                         if i.filename.startswith(".rockbox/rocks/apps/") and i.filename.endswith(".rock"))
        for name, page in rockbox_plugins.PLUGINS.items():
            put(stage, f"data/podium/disk/.rockbox/rocks/apps/{name}",
                rockbox_plugins.build(reference, page), 0o644)
    return ipod[ROCKBOX_HEADER:]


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


def stage_radio_firmware(stage: Path, system_img) -> None:
    """Stage the reviewed radio firmware files from the owner's stock
    system.img under data/podium/radiofw; S90conduit installs them with
    Y2Linux's own installer at the next start. Nothing when system_img is
    None. The files come only from the owner's image and stay in the
    owner's package."""
    if system_img:
        radio_firmware.extract(Path(system_img), stage / "data/podium/radiofw")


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
    ap.add_argument("--ipsw", required=True, type=Path)
    ap.add_argument("--rockbox", required=True, type=Path)
    ap.add_argument("--host", default="root@10.42.0.1")
    ap.add_argument("--key", default="~/.ssh/y2_ed25519")
    ap.add_argument("--dry-run", action="store_true", help="build and list, do not install")
    ap.add_argument("--bundle", type=Path, help="write an update package for the microSD card instead")
    ap.add_argument("--keep-usb-network", action="store_true",
                    help="development: keep the USB network (SSH) beside the drive in disk mode")
    ap.add_argument("--radio-firmware", type=Path, metavar="SYSTEM_IMG",
                    help="the stock Innioasis system.img: adds Wi-Fi/Bluetooth/FM firmware from it")
    args = ap.parse_args()

    missing = [str(src) for src, _, _ in BUILT if not src.exists()]
    if missing:
        raise SystemExit("not built yet: " + ", ".join(missing))

    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        osos, firmware = from_ipsw(args.ipsw)
        put(stage, "data/podium/guest/osos.bin", osos, 0o644)
        put(stage, "data/podium/guest/firmware.bin", firmware, 0o644)
        put(stage, "data/podium/rb/rockbox.bin", from_rockbox(args.rockbox, stage), 0o644)
        for src, rel, mode in staged_files():
            put(stage, rel, src.read_bytes(), mode)
        stage_owner_key(stage, args.key)
        stage_radio_firmware(stage, args.radio_firmware)
        if args.keep_usb_network:
            put(stage, "data/podium/usb-keep-network", b"", 0o644)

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
        ssh(args, "/etc/init.d/S85user-debug start; /etc/init.d/S90conduit start >/dev/null 2>&1")
        print("selector started")
    return 0


if __name__ == "__main__":
    sys.exit(main())
