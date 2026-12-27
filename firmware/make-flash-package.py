#!/usr/bin/env python3
"""Build a flashable Y2Linux + vPod package for SP Flash Tool, Innioasis
Updater CE and mtkclient.

The package is a Y2Linux release (the "first-install" folder) whose system
image (Y2ROOT.img, the ANDROID partition) also carries the vPod:

    /usr/bin/podium-*                    the selector, front end and tools
    /etc/init.d/S90conduit, S85user-debug
    /etc/init.d/reborn.disabled          the stock interface's start script, renamed so the
                                         selector owns the display at boot
    /usr/share/podium/seed/podium/...    the guest runtime, the iPod software
                                         and Rockbox, copied to /data/podium
                                         at the first start (S90conduit)

Every other image is the release's own, byte for byte. Only the partitions
the release itself writes are in the package: BOOTIMG, RECOVERY, ANDROID and
USRDATA. Preloader, LK, partition tables, NVRAM, calibration, PROTECT and
SECCFG are never part of it.

The package is made from files the owner supplies (the Y2Linux release, an
iPod Video IPSW, the Rockbox zips and the reviewed radio firmware). The
images and blobs stay outside source control; the owner publishes them as
release assets.

Usage:
    python3 firmware/make-flash-package.py \\
        --release .cache/Y2Linux-...-first-install-unpacked/Y2Linux-...-first-install \\
        --ipsw iPod_25.1.3.ipsw --rockbox rockbox-ipodvideo-4.0.zip --out DIR

Writes DIR/<release>-vpod/ (the folder to load in SP Flash Tool, with
flash-mtkclient.py, install.md and VPOD-FLASH.md) and DIR/<release>-vpod.zip
(the same folder, for Updater CE). Needs debugfs and e2fsck (e2fsprogs).
"""
from __future__ import annotations

import argparse
import atexit
import datetime
import hashlib
import importlib.util
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

import boot_image_check

HERE = Path(__file__).resolve().parent
# The reviewed radio firmware extracted from the owner's stock image. It is
# kept outside git with the other large inputs; a package must carry it so a
# flashed player has Wi-Fi, Bluetooth and FM without a later system.img copy.
RADIO_CACHE = HERE / ".cache" / "radiofw"
def stage_wifi_guest(ssh_on: bool, explicit: bool) -> bool:
    """Whether this image carries the in-guest Wi-Fi SSH switch.

    SSH over Wi-Fi does not use the USB port: the Wi-Fi Dropbear is a separate
    listener, so a guest that takes the controller with its own USB stack still
    leaves it reachable. Keeping it up is therefore part of "SSH on", not a
    second developer mode. An image that leaves SSH off must not get the switch
    by itself, because ssh_no wins; an explicit --wifi-ssh-guest pre-stages the
    preference for an image whose owner enables SSH later.
    """
    return bool(explicit or ssh_on)


# What an experience *defaults* to. Every package carries the same complete
# Classic firmware base (RepriseOS, Apple's 2.0.5 OS, the Classic firmware
# partition, Rockbox 6G, PodBox, RockPod with their drive folders, the stock
# /.rockbox placeholder, the extension set and the desktop when its root tar is
# given). A preset only chooses the default boot target and which rows the
# Iridium menu shows; it never removes payloads from the image, so any package
# can switch flavour or re-onboard offline.
EXPERIENCE_PRESETS = {
    "iridium": {"systems": "reprise,rockbox,classic,desktop", "no_reborn": True},
    # The iPod experience boots straight into the reprise Classic 6G/7G guest.
    "ipod": {"single": "reprise", "systems": "reprise", "no_desktop": True, "no_reborn": True,
             "no_packages": True},
    "rockbox": {"single": "rockbox", "systems": "rockbox", "no_desktop": True, "no_reborn": True,
                "no_packages": True},
    "desktop": {"single": "desktop", "systems": "desktop", "no_reborn": True},
    # First-install packages, one firmware each. They boot straight into the
    # target Classic firmware and hide the desktop, Firefox and package rows
    # from the menu; the other firmwares stay staged for a later switch.
    "vpod-reprise": {"single": "reprise", "systems": "reprise",
                     "no_desktop": True, "no_reborn": True, "no_packages": True},
    "vpod-rockbox": {"single": "rockbox:ipod6g", "systems": "rockbox:ipod6g",
                     "no_desktop": True, "no_reborn": True, "no_packages": True},
    "vpod-podbox": {"single": "rockbox:podbox", "systems": "rockbox:podbox",
                    "no_desktop": True, "no_reborn": True, "no_packages": True},
    "vpod-rockpod": {"single": "rockbox:rockpod", "systems": "rockbox:rockpod",
                     "no_desktop": True, "no_reborn": True, "no_packages": True},
    "vpod-classic": {"single": "classic", "systems": "classic",
                     "no_desktop": True, "no_reborn": True, "no_packages": True},
}
# Classic Rockbox builds: folder /podium/rb/<id>, label lines and the published
# release the player updates from. Every one carries the ip6g model tag.
CLASSIC_ROCKBOX_FORKS = {
    "ipod6g": ("Rockbox 6G", "Classic 4.0",
               "https://download.rockbox.org/release/4.0/rockbox-ipod6g-4.0.zip"),
    "podbox": ("PodBox", "Rockbox fork",
               "https://github.com/anthonyfletcher/podbox/releases/latest/download/rockbox-ipod6g.zip"),
    "rockpod": ("RockPod", "Rockbox fork",
                "https://github.com/nuxcodes/rockpod/releases/latest/download/rockbox-ipod6g.zip"),
}
FIRMWARE_PRESET_SLUGS = {
    "vpod-reprise": "RepriseOS",
    "vpod-rockbox": "Rockbox-6G",
    "vpod-podbox": "PodBox",
    "vpod-rockpod": "RockPod",
    "vpod-classic": "iPod-Classic",
}
# The panel's native frame, and the contract file the selector reads at boot.
PANEL_WIDTH = 480
PANEL_HEIGHT = 360
EXPERIENCE_FILE = "data/podium/experience"
# Homebrew installs e2fsprogs (debugfs, e2fsck) keg-only on macOS.
for _extra in ("/opt/homebrew/opt/e2fsprogs/sbin", "/usr/local/opt/e2fsprogs/sbin"):
    if os.path.isdir(_extra) and _extra not in os.environ.get("PATH", ""):
        os.environ["PATH"] = _extra + os.pathsep + os.environ.get("PATH", "")

# The partitions this package may write, and nothing else. A release whose
# scatter file downloads any other partition is refused. LOGO is added by
# the package itself: the Y2Linux release leaves that row undownloaded.
ALLOWED = {"BOOTIMG", "RECOVERY", "ANDROID", "USRDATA"}

# Release files the package must contain.
IMAGES = {"BOOTIMG": "BOOTIMG.img", "RECOVERY": "RECOVERY.img",
          "ANDROID": "Y2ROOT.img", "USRDATA": "Y2DATA.img"}
LOGO_IMAGE = "logo.bin"
LOGO_START = 0x4400000
LOGO_SIZE = 0x300000

# On this board the DA's "legacy" addresses (the scatter file's
# linear_start_addr) lie 8912896 bytes above the native EMMC_USER addresses
# that mtkclient writes (metadata/storage-addressing.json: legacy_da
# non_user_prefix_bytes).
LEGACY_TO_NATIVE = 8912896


def load_installer():
    """Import install-vpod.py, which knows how to stage the vPod files."""
    spec = importlib.util.spec_from_file_location("install_vpod", HERE / "install-vpod.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha256(p: Path) -> str:
    """SHA-256 of a file, as hex, read in 1 MB pieces."""
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def package_files(release: Path, output: Path) -> list[Path]:
    """Return the exact files that make up the release package.

    The input release defines the payload and documentation set; the
    generated guides are added explicitly.  Scanning ``output`` would also
    pick up a debug script, ``__pycache__`` or a read-back file and checksum
    it, leaving a ZIP whose checksum list names files it does not contain.
    Updater metadata and icons stay out of the package.
    """
    names = {p.relative_to(release) for p in release.rglob("*")
             if p.is_file() and output not in p.parents
             and "__pycache__" not in p.parts
             and p.suffix != ".pyc"
             and p.name not in {".DS_Store", "SHA256SUMS", "fw_package.ini",
                                "updater.png", "updater.jpg"}}
    names.update({Path("install.md"), Path("VPOD-FLASH.md"), Path("flash-mtkclient.py"),
                  Path(LOGO_IMAGE)})
    return [output / name for name in sorted(names, key=lambda p: p.as_posix())]


def sync_manifest_image(manifest: dict, output: Path, filename: str) -> None:
    """Update every manifest record that describes a repacked image.

    The image may have changed length as well as digest (repacking the boot
    splash does both).  A flasher that trusts a stale length writes only the
    first part of a boot image and leaves its ramdisk truncated, so update the
    payload records used by both the raw and SP Flash Tool paths, and the
    top-level recovery entry when that image changed.
    """
    path = output / filename
    size = path.stat().st_size
    digest = sha256(path)
    for payload in manifest.get("payloads", []):
        for key in ("raw", "spft"):
            record = payload.get(key)
            if isinstance(record, dict) and record.get("file") == filename:
                record["size_bytes"] = size
                record["sha256"] = digest
    recovery = manifest.get("recovery_image")
    if isinstance(recovery, dict) and recovery.get("file") == filename:
        recovery["size_bytes"] = size
        recovery["sha256"] = digest


def scatter_rows(path: Path) -> list[dict]:
    """The rows of a scatter file that SP Flash Tool downloads."""
    rows, cur = [], {}
    for line in path.read_text().splitlines():
        line = line.strip()
        if line.startswith("- partition_index"):
            if cur:
                rows.append(cur)
            cur = {}
        elif ":" in line:
            k, v = line.split(":", 1)
            cur[k.strip()] = v.strip()
    if cur:
        rows.append(cur)
    return [r for r in rows if r.get("is_download") == "true"]


def check_release(release: Path) -> dict[str, int]:
    """Refuse a release that writes partitions outside ALLOWED, and return
    the native EMMC_USER start of each image's partition."""
    starts = {}
    for name in ("MT6582_Android_scatter.txt", "MT6582_preserve_data_scatter.txt"):
        for row in scatter_rows(release / name):
            part = row["partition_name"]
            if part not in ALLOWED:
                raise SystemExit(f"{name}: downloads {part}, which this package never writes")
            if row.get("file_name") != IMAGES[part]:
                raise SystemExit(f"{name}: {part} points at {row.get('file_name')}")
            starts[part] = int(row["linear_start_addr"], 16) - LEGACY_TO_NATIVE
    for f in IMAGES.values():
        if not (release / f).is_file():
            raise SystemExit(f"{release}: {f} missing")
    starts["LOGO"] = LOGO_START
    return starts


def scatter_all_rows(path: Path) -> list[dict]:
    """Every scatter row, including those the release does not download."""
    rows, cur = [], {}
    for line in path.read_text().splitlines():
        line = line.strip()
        if line.startswith("- partition_index"):
            if cur:
                rows.append(cur)
            cur = {}
        elif ":" in line:
            k, v = line.split(":", 1)
            cur[k.strip()] = v.strip()
    if cur:
        rows.append(cur)
    return [r for r in rows if "partition_name" in r]


def enable_logo_scatter(path: Path) -> None:
    """Point the LOGO row at logo.bin and mark it for download."""
    lines = path.read_text().splitlines(True)
    out, in_logo = [], False
    for line in lines:
        stripped = line.strip()
        if stripped.startswith("- partition_index"):
            in_logo = False
        if stripped == "partition_name: LOGO":
            in_logo = True
        if in_logo and stripped.startswith("file_name:"):
            line = line[: line.index("file_name:")] + "file_name: logo.bin\n"
        if in_logo and stripped.startswith("is_download:"):
            line = line[: line.index("is_download:")] + "is_download: true\n"
        out.append(line)
    path.write_text("".join(out))
    rows = {r["partition_name"]: r for r in scatter_all_rows(path)}
    logo = rows.get("LOGO")
    if not logo or logo.get("is_download") != "true" or logo.get("file_name") != LOGO_IMAGE:
        raise SystemExit(f"{path.name}: LOGO row was not enabled")
    if int(logo["physical_start_addr"], 16) != LOGO_START:
        raise SystemExit(f"{path.name}: LOGO starts at {logo['physical_start_addr']}")
    if int(logo["partition_size"], 16) != LOGO_SIZE:
        raise SystemExit(f"{path.name}: LOGO size {logo['partition_size']}")


def write_logo_image(out: Path, single: str = "") -> None:
    """Build logo.bin beside the other package images."""
    script = HERE / "poc" / "make-iridium-logo.py"
    dest = out / LOGO_IMAGE
    brand = "apple" if single else "iridium"
    subprocess.run([sys.executable, str(script), "--out", str(dest), "--brand", brand], check=True)
    if dest.stat().st_size != LOGO_SIZE:
        raise SystemExit(f"logo.bin is {dest.stat().st_size} bytes, expected {LOGO_SIZE}")


def debugfs(image: Path, script: str) -> None:
    """Run a debugfs command script on an ext4 image (read-write)."""
    with tempfile.NamedTemporaryFile("w", suffix=".debugfs", delete=False) as f:
        f.write(script)
    r = subprocess.run(["debugfs", "-w", "-f", f.name, str(image)], capture_output=True, text=True)
    Path(f.name).unlink()
    # debugfs reports a failed command on stderr but still exits 0.
    errors = [l for l in r.stderr.splitlines()
              if l and not l.startswith("debugfs ") and "Allocated inode" not in l]
    if r.returncode != 0 or errors:
        raise SystemExit("debugfs failed:\n" + "\n".join(errors[:20]))


def install_radio_firmware(image: Path, files: dict[str, bytes]) -> None:
    """Put the verified radio files where Y2Linux's own installer leaves them.

    The kernel and `y2-platform firmware status` read /data/firmware/mt6582
    (FM patches in its mt6627/ folder). Without them the player shows the
    Firmware folder and asks for the stock system.img, so a first flash
    carries them in the data image and the radios are Ready at the first boot.
    """
    with tempfile.TemporaryDirectory() as tmp:
        cmds = ["mkdir /firmware", "mkdir /firmware/mt6582", "mkdir /firmware/mt6582/mt6627"]
        for d in ("/firmware", "/firmware/mt6582", "/firmware/mt6582/mt6627"):
            cmds += [f"sif {d} mode 040755", f"sif {d} uid 0", f"sif {d} gid 0"]
        for name, data in sorted(files.items()):
            src = Path(tmp) / name
            src.write_bytes(data)
            dest = ("/firmware/mt6582/mt6627/" if name.startswith("mt6627_")
                    else "/firmware/mt6582/") + name
            cmds += [f'write "{src}" "{dest}"', f"sif {dest} mode 0100644",
                     f"sif {dest} uid 0", f"sif {dest} gid 0"]
        debugfs(image, "\n".join(cmds) + "\n")


DESKTOP_RO_DIR = "opt/iridium/desktop-ro"

# The Classic 6G/7G guest is a separate body from the Video one: the front end
# boots /data/podium/guest/classic/reprise.bin on the Classic machine when the
# file exists, and a Rockbox build whose folder is /data/podium/rb/ipod6g runs
# there too. Both are too large for the system image's seed (10.7 MB plus a
# 9 MB Rockbox tree against ~17 MiB free), so they are written straight into
# the data image, whose root is mounted at /data on the player.
CLASSIC_DIR = "podium/guest/classic"
CLASSIC_ROCKBOX_ID = "ipod6g"

# The tracked Classic guest set: Apple's decrypted 2.0.5 OS body, the built CFW
# body and the RVX extension set. They live in the tree, so a package that runs
# the Classic guest needs no extra download or unpacked IPSW.
CLASSIC_INPUTS = HERE / "guest" / "classic-2.0.5"
CLASSIC_PATCH = HERE / "patches" / "classic" / "read10-direct-055.patch"

# The iPod Classic 2.0.5 firmware partition: the fonts and resources the OS
# reads before its first screen. RepriseOS and the iPod Classic cannot start
# without it, and a package that left it out showed "Classic disk not found"
# after every set-up (all of them did until 2026-12-22, because the option
# that staged it had no default and nothing said it was missing). So it is
# checked before the build starts and read back from the finished image.
# It lives in the system image: erasing the data, or flashing with the data
# kept, must not lose it. podium-drive gives the iPod its own copy in /data.
CLASSIC_FW_PATH = "usr/share/podium/fw-38.9.0.5"
CLASSIC_FW_CACHE = HERE / ".cache" / "classic" / "qemu" / "Firmware-38.9.0.5"

# The shared Classic Rockbox builds: every experience carries all three so a
# player can change its Rockbox slot without a reflash. tools/fetch-first-install-inputs
# keeps them in the cache; an explicit --classic-* flag overrides the path.
CI_INPUTS = HERE / ".cache" / "ci-inputs"
CLASSIC_ROCKBOX_INPUTS = {
    "ipod6g": CI_INPUTS / "rockbox-ipod6g-4.0.zip",
    "podbox": CI_INPUTS / "podbox-rockbox-ipod6g.zip",
    "rockpod": CI_INPUTS / "rockpod-rockbox-ipod6g.zip",
}


def classic_firmware_error(path: Path | None) -> str | None:
    """Why path is not a usable iPod Classic firmware partition, or None.
    The mark is the one podium-drive looks for before it starts the iPod;
    tools/fetch-classic-firmware has already checked the whole file's hash."""
    fetch = "run tools/fetch-classic-firmware, or pass --classic-fw FILE"
    if path is None or not path.is_file():
        return f"no iPod Classic firmware partition at {path}: {fetch}"
    with path.open("rb") as f:
        f.seek(0x100)
        mark = f.read(4)
    if mark != b"]ih[" or path.stat().st_size % 512:
        return f"{path} is not an iPod Classic firmware partition: {fetch}"
    return None


UPDATE_ICON_IRIDIUM = HERE / "branding" / "updater-iridium.png"
UPDATE_ICON_REPRISEOS = HERE / "branding" / "updater-repriseos.png"


def install_classic_guest(image: Path, installer, reprise: Path | None,
                          rockbox_builds: list[tuple[str, Path, str, str, str]],
                          osos: Path | None = None,
                          rvx: Path | None = None, version: Path | None = None,
                          view: Path | None = None, default_build: str = "") -> list[str]:
    """Stage the Classic 2.0.5 guests in the data image, ready at first boot.

    Writes the Reprise body the player boots as the Classic guest, Apple's OS
    body beside it (the fallback the runtime selects when no CFW body exists),
    the RVX extension set the classic updater installs, its release marker, and
    each Rockbox build in rockbox_builds as (id, zip, label, detail, url): its
    firmware, selector label, update address, Classic marker and its complete
    .rockbox template in /podium/rb/<id>/. The package's default build (or the
    first build when none matches) is copied to the single visible
    /podium/disk/.rockbox folder; the other builds stay off the vPod drive
    until the owner selects one. The owner's Classic library view
    (the 4 KiB-block view of the microSD vPod drive) goes in the same image
    when given. Every file is created root-owned; the data image is the volume
    the runtime reads, so nothing has to be copied to the player after a flash.
    The Classic firmware partition is not here but in the system image
    (CLASSIC_FW_PATH), where erasing the data cannot remove it. Returns a
    short description of what was staged.
    """
    done: list[str] = []

    def exists(path: str) -> bool:
        """True when path is already in the image (its own folders keep modes)."""
        r = subprocess.run(["debugfs", "-R", f'stat "{path}"', str(image)],
                           capture_output=True, text=True)
        return "Inode:" in r.stdout

    cmds: list[str] = []

    def mkdir(path: str, mode: int = 0o40755) -> None:
        """Create path root-owned with mode, unless the image already has it."""
        if exists(path):
            return
        cmds.extend([f'mkdir "{path}"', f'sif "{path}" mode 0{mode:o}',
                     f'sif "{path}" uid 0', f'sif "{path}" gid 0'])

    def put(src: Path, dest: str, mode: int = 0o100644) -> None:
        """Write a host file at dest, root-owned with mode."""
        cmds.extend([f'write "{src}" "{dest}"', f'sif "{dest}" mode 0{mode:o}',
                     f'sif "{dest}" uid 0', f'sif "{dest}" gid 0'])

    for d in ("/podium", "/podium/guest", "/podium/real", f"/{CLASSIC_DIR}",
              "/podium/rb", "/podium/disk", "/podium/classic-view", "/podium/classic-view/real"):
        mkdir(d)

    # The staging tree must outlive the debugfs run: debugfs reads every source
    # file when it executes the command list, so the temporary directory is
    # held open until after that call.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        if reprise:
            put(reprise, f"/{CLASSIC_DIR}/reprise.bin")
            done.append(f"{reprise.name} at /{CLASSIC_DIR}/reprise.bin")

        if osos:
            put(osos, f"/{CLASSIC_DIR}/osos-2.0.5.body")
            done.append(f"{osos.name} at /{CLASSIC_DIR}/osos-2.0.5.body")
            # The signed RepriseOS release recipe the body was built from, and
            # the release key: with the 2.0.5 image above, the player can
            # rebuild or update RepriseOS by itself (reprise-assemble,
            # iridium-reprise-update.sh --assemble / --update).
            release = CLASSIC_INPUTS / "release"
            if (release / "classic-manifest.json").is_file():
                mkdir(f"/{CLASSIC_DIR}/release")
                for src in sorted(release.iterdir()):
                    if src.name == "release-key.pem":
                        put(src, f"/{CLASSIC_DIR}/repriseos-release.pem")
                    elif src.is_file():
                        put(src, f"/{CLASSIC_DIR}/release/{src.name}")
                done.append(f"RepriseOS release recipe at /{CLASSIC_DIR}/release")

        if version and version.is_file():
            put(version, f"/{CLASSIC_DIR}/REPRISE-VERSION")
            done.append(f"{version.name} at /{CLASSIC_DIR}/REPRISE-VERSION")

        if view and view.is_dir():
            view_files = ("classic-view.img", "classic-view.size", "classic.extents")
            missing = [name for name in view_files if not (view / name).is_file()]
            if missing:
                raise SystemExit(f"classic view {view} is missing: {', '.join(missing)}")
            for name in view_files:
                put(view / name, f"/podium/classic-view/real/{name}")
            done.append("Classic library view at /podium/classic-view/real")

        if (reprise or osos) and CLASSIC_PATCH.is_file():
            mkdir(f"/{CLASSIC_DIR}/image-patches")
            put(CLASSIC_PATCH, f"/{CLASSIC_DIR}/image-patches/{CLASSIC_PATCH.name}")
            done.append(f"{CLASSIC_PATCH.name} at /{CLASSIC_DIR}/image-patches")

        # Exact identity of the captured real Classic (MB565, 8M8371TA2C7,
        # GUID 000A2700137F2820) with its own SysInfo files. The Classic guest
        # identity selects the captured profile so USB, SysInfo and Checkpoint
        # agree instead of falling back to a generic Video identity.
        ident = CLASSIC_INPUTS / "identity"
        for name, dest in (("real-identity.env", "/podium/real-identity"),
                           ("SysInfo", "/podium/real/SysInfo"),
                           ("SysInfoExtended", "/podium/real/SysInfoExtended")):
            if (ident / name).is_file():
                put(ident / name, dest)
        if (ident / "real-identity.env").is_file():
            ident_guest = tmp / "identity"
            ident_guest.write_text("real\n")
            if exists("/podium/guest/identity"):
                cmds.append('rm "/podium/guest/identity"')
            put(ident_guest, "/podium/guest/identity")
            done.append("captured Classic identity at /podium/guest/identity")

        if rvx and rvx.is_dir():
            mkdir(f"/{CLASSIC_DIR}/extensions")
            count = 0
            for src in sorted(rvx.glob("*.rvx")):
                put(src, f"/{CLASSIC_DIR}/extensions/{src.name}")
                count += 1
            if count:
                done.append(f"{count} RVX extensions at /{CLASSIC_DIR}/extensions")
        default_root = None
        default_name = ""
        for fid, zip_path, rb_name, rb_detail, rb_url in rockbox_builds:
            stage = tmp / f"stage-{fid}"
            # Every Classic build carries the 'ip6g' model tag; asking for it
            # here keeps a Video build from being installed as a Classic one.
            mkdir(f"/podium/rb/{fid}")
            binary = installer.from_rockbox(zip_path, stage, ".rockbox", b"ip6g")
            (tmp / f"rb-{fid}.bin").write_bytes(binary)
            put(tmp / f"rb-{fid}.bin", f"/podium/rb/{fid}/rockbox.bin")
            (tmp / f"rb-{fid}.label").write_text(f"{rb_name}\n{rb_detail}\n")
            put(tmp / f"rb-{fid}.label", f"/podium/rb/{fid}/label")
            (tmp / f"rb-{fid}.url").write_text(rb_url + "\n")
            put(tmp / f"rb-{fid}.url", f"/podium/rb/{fid}/url")
            # Tells the front end to boot this build on the iPod Classic 6G/7G
            # machine (the stock ipod6g id is known by name already).
            (tmp / f"rb-{fid}.classic").write_text("ip6g\n")
            put(tmp / f"rb-{fid}.classic", f"/podium/rb/{fid}/classic")
            root = stage / "data" / "podium" / "disk" / ".rockbox"
            # from_rockbox has already staged our bespoke add-ons in this
            # build's rocks/apps: native where the ABI matches, generated
            # hypercall plugins with this build's own header otherwise. Keep
            # the complete build as an internal template; all builds use
            # .rockbox when selected, never a visible .rockbox-<id> folder.
            mkdir(f"/podium/rb/{fid}/.rockbox")
            count = 0
            for src in sorted(root.rglob("*")):
                rel = src.relative_to(root).as_posix()
                dest = f"/podium/rb/{fid}/.rockbox/{rel}"
                if src.is_dir():
                    mkdir(dest, 0o40755)
                else:
                    put(src, dest)
                    count += 1
            if default_root is None or fid == default_build:
                default_root = root
                default_name = fid
            done.append(f"{rb_name} ({count} files) at /podium/rb/{fid}/.rockbox")

        # The vPod drive carries one Rockbox folder, .rockbox, with the
        # package's default build; the other builds stay internal until the
        # owner onboards one.
        if rockbox_builds and default_root is not None:
            mkdir("/podium/disk/.rockbox")
            count = 0
            for src in sorted(default_root.rglob("*")):
                rel = src.relative_to(default_root).as_posix()
                dest = f"/podium/disk/.rockbox/{rel}"
                if src.is_dir():
                    mkdir(dest, 0o40755)
                else:
                    put(src, dest)
                    count += 1
            done.append(f"{default_name} ({count} files) in the visible /.rockbox folder")

        if cmds:
            debugfs(image, "\n".join(cmds) + "\n")
    return done


def stage_desktop_ro(stage: Path, desktop_tar: Path) -> int:
    """Stage the desktop paths that live in the system image.

    The desktop root is split because the 800 MB data image cannot hold the
    release plus the whole desktop.  These paths are mounted into the
    desktop by iridium-desktop at session start.  Directories, regular
    files and symlinks keep their modes; inject() recreates the symlinks in
    the image.  Returns the number of staged files and symlinks.
    """
    import iridium_data
    dest = stage / DESKTOP_RO_DIR
    n = 0

    def prepare_parent(target: Path) -> None:
        """Create the target's parents and keep its mount path traversable."""
        target.parent.mkdir(parents=True, exist_ok=True)
        parent = target.parent
        while parent != dest and parent != parent.parent:
            os.chmod(parent, 0o755)
            parent = parent.parent
    with tarfile.open(desktop_tar) as t:
        for m in t:
            name = m.name[2:] if m.name.startswith("./") else m.name
            if not name.startswith("desktop/"):
                continue
            inner = name[len("desktop/"):]
            if not any(inner == p.rstrip("/") or inner.startswith(p)
                       for p in iridium_data.DESKTOP_RO_PATHS):
                continue
            if any(inner == p.rstrip("/") or inner.startswith(p)
                   for p in iridium_data.STRIP_PREFIXES):
                continue
            if inner in iridium_data.OVERLAY_FILES:
                continue
            target = dest / inner
            prepare_parent(target)
            if m.isdir():
                target.mkdir(parents=True, exist_ok=True)
                os.chmod(target, m.mode & 0o7777)
            elif m.isreg():
                target.write_bytes(t.extractfile(m).read())
                os.chmod(target, m.mode & 0o7777)
                n += 1
            elif m.issym():
                if target.exists() or target.is_symlink():
                    target.unlink()
                target.symlink_to(m.linkname)
                n += 1
    for rel, mode in iridium_data.OVERLAY_FILES.items():
        if not any(rel == p.rstrip("/") or rel.startswith(p)
                   for p in iridium_data.DESKTOP_RO_PATHS):
            continue
        target = dest / rel
        prepare_parent(target)
        target.write_bytes((iridium_data.OVERLAY_DIR / rel).read_bytes())
        os.chmod(target, mode)
        n += 1
    return n


def inject(image: Path, stage: Path, stamp: str, splash: bytes | None = None) -> int:
    """Put the staged vPod files into the system image. Returns the count.
    splash: see iridium_channel.patch_boot; both images get the same one."""
    cmds, dirs, n = [], set(), 0

    def exists(path: str) -> bool:
        """True when path is already in the image (its own folders keep
        their owners and modes)."""
        r = subprocess.run(["debugfs", "-R", f'stat "{path}"', str(image)], capture_output=True, text=True)
        return "Inode:" in r.stdout

    def mkdirs(path: str) -> None:
        """mkdir every missing parent of path, root-owned, mode 755."""
        parts = path.strip("/").split("/")[:-1]
        for i in range(1, len(parts) + 1):
            d = "/" + "/".join(parts[:i])
            if d not in dirs:
                dirs.add(d)
                if exists(d):
                    continue
                cmds.append(f'mkdir "{d}"')
                cmds.append(f'sif "{d}" mode 040755')
                cmds.append(f'sif "{d}" uid 0')
                cmds.append(f'sif "{d}" gid 0')

    for src in sorted(p for p in stage.rglob("*") if p.is_file() or p.is_symlink()):
        rel = src.relative_to(stage).as_posix()
        # The system parts go to their places; /data parts go to the seed.
        dst = "/" + rel if not rel.startswith("data/") else "/usr/share/podium/seed/" + rel[len("data/"):]
        mkdirs(dst)
        if src.is_symlink():
            # Desktop trees use symlinks (for example usr/share/xkeyboard-config-2
            # -> X11/xkb); copying the target as a regular file would duplicate
            # it and change what the desktop sees.
            cmds += [f'rm "{dst}"', f'symlink "{dst}" "{os.readlink(src)}"',
                     f'sif "{dst}" mode 0120777', f'sif "{dst}" uid 0', f'sif "{dst}" gid 0']
            n += 1
            continue
        mode = 0o100755 if src.stat().st_mode & 0o111 else 0o100644
        cmds += [f'rm "{dst}"', f'write "{src}" "{dst}"', f'sif "{dst}" mode 0{mode:o}',
                 f'sif "{dst}" uid 0', f'sif "{dst}" gid 0']
        n += 1
    stamp_file = stage.parent / "STAMP"
    stamp_file.write_text(stamp + "\n")
    # SUMS: each seeded /data/podium file's SHA-256, so S90conduit can tell a
    # default the owner left alone (updated) from one they changed or removed
    # (kept as it is).
    sums = stage.parent / "SUMS"
    seed = stage / "data" / "podium"
    sums.write_text("".join(
        f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(seed).as_posix()}\n"
        for p in sorted(seed.rglob("*")) if p.is_file()) if seed.is_dir() else "")
    cmds += [f'rm /usr/share/podium/seed/SUMS', f'write "{sums}" /usr/share/podium/seed/SUMS',
             'sif /usr/share/podium/seed/SUMS uid 0', 'sif /usr/share/podium/seed/SUMS gid 0',
             'rm /usr/share/podium/seed/STAMP',
             f'write "{stamp_file}" /usr/share/podium/seed/STAMP',
             'sif /usr/share/podium/seed/STAMP uid 0', 'sif /usr/share/podium/seed/STAMP gid 0']
    # The stock interface would start after the selector (S90reborn sorts after
    # S90conduit) and take the display: keep it, but not as a start script.
    if exists("/etc/init.d/S90reborn"):
        if exists("/etc/init.d/reborn.disabled"):
            cmds.append('rm /etc/init.d/reborn.disabled')
        cmds += ['ln /etc/init.d/S90reborn /etc/init.d/reborn.disabled',
                 'unlink /etc/init.d/S90reborn']
    # Preserve upstream /usr/libexec/reborn-splash before replacing with Iridium splash.
    # The rootfs stage is a directory of metadata, not a tree with libexec files,
    # so test the image's own paths. Copy via a host temp file rather than debugfs "ln"
    # because debugfs "rm" frees the inode. Always patch the root image: leaving the
    # stock binary here showed the upstream Y2LINUX - REBORN wordmark at boot.
    if exists("/usr/libexec/reborn-splash") or exists("/usr/libexec/reborn-splash.y2linux"):
        orig_splash = stage.parent / "reborn-splash.y2linux"
        patched_splash = stage.parent / "reborn-splash.iridium"
        src_path = "/usr/libexec/reborn-splash.y2linux" if exists("/usr/libexec/reborn-splash.y2linux") else "/usr/libexec/reborn-splash"
        subprocess.run(["debugfs", "-R", f'dump "{src_path}" "{orig_splash}"', str(image)],
                       capture_output=True, check=True)
        if not exists("/usr/libexec/reborn-splash.y2linux"):
            cmds += [f'write "{orig_splash}" "/usr/libexec/reborn-splash.y2linux"',
                     'sif "/usr/libexec/reborn-splash.y2linux" mode 0100755',
                     'sif "/usr/libexec/reborn-splash.y2linux" uid 0',
                     'sif "/usr/libexec/reborn-splash.y2linux" gid 0']
        if splash is None:
            sys.path.insert(0, str(HERE / "poc"))
            import patch_reborn_splash
            splash = patch_reborn_splash.patch_bytes(orig_splash.read_bytes())
        patched_splash.write_bytes(splash)
        cmds += [f'rm "/usr/libexec/reborn-splash"',
                 f'write "{patched_splash}" "/usr/libexec/reborn-splash"',
                 'sif "/usr/libexec/reborn-splash" mode 0100755',
                 'sif "/usr/libexec/reborn-splash" uid 0',
                 'sif "/usr/libexec/reborn-splash" gid 0']

    # Ensure build-mode toggles from a previous Iridium image do not persist
    # across opposite flags (--no-owner-key vs --ssh-on / --wifi-ssh-guest).
    stale_rms = [
        'rm "/usr/share/podium/owner_key.pub"',
        'rm "/usr/share/podium/ssh_on"',
        'rm "/usr/share/podium/seed/podium/flags/manual/ssh_no"',
        'rm "/usr/share/podium/seed/podium/flags/manual/wifi_ssh_guest"',
    ]

    # "rm" of a file that is not there yet is reported but harmless: run the
    # removals on their own, ignoring their errors, then the rest.
    removals = "\n".join(stale_rms + [c for c in cmds if c.startswith("rm ")]) + "\n"
    subprocess.run(["debugfs", "-w", "-f", "/dev/stdin", str(image)], input=removals,
                   capture_output=True, text=True)
    debugfs(image, "\n".join(c for c in cmds if not c.startswith("rm ")) + "\n")
    return n


MTKCLIENT = r'''#!/usr/bin/env python3
"""Flash this package with mtkclient in one connection (Linux/macOS).

    python3 flash-mtkclient.py /path/to/mtkclient [--keep-data] [--check-only] [--force]

Run it, then connect the switched-off Y2 by USB. It writes BOOTIMG,
RECOVERY, ANDROID (Y2ROOT.img), LOGO (logo.bin) and, unless --keep-data,
USRDATA (Y2DATA.img) at their native EMMC_USER offsets, and nothing else.

Before anything is written, every target is read and must hold what that
partition holds: an Android boot image, or an ext4 file system with the same
volume label as the image going there. A wrong offset, or a player with a
different layout, stops it with nothing written. --force skips that identity
check for a player whose partitions are already damaged (a full first install
replaces every one of the four anyway); the image checksums and the read-back
of every write still apply. After each write, the first 4 MB are read back and
compared.
"""
import hashlib
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROWS = """%ROWS%"""
CHECK = 0x1000                  # bytes read from each target before writing
VERIFY = 4 << 20                # bytes read back after each write


def label(head: bytes) -> bytes:
    """The ext4 volume label, or None when head holds no ext4 superblock."""
    sb = head[1024:2048]
    if sb[0x38:0x3a] != b"\x53\xef":
        return None
    return sb[0x78:0x88].rstrip(b"\0")


def main() -> int:
    """Check every target, then write and verify each image."""
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, sys.argv[1])
    keep = "--keep-data" in sys.argv
    check_only = "--check-only" in sys.argv
    force = "--force" in sys.argv
    rows = []
    for line in ROWS.strip().splitlines():
        name, file, off, size, kind = line.split()
        if name == "USRDATA" and keep:
            continue
        rows.append((name, HERE / file, int(off, 16), int(size, 16), kind))
    sums = dict(l.split("  ", 1)[::-1] for l in (HERE / "SHA256SUMS").read_text().splitlines())
    for name, file, off, size, kind in rows:
        h = hashlib.sha256(file.read_bytes()).hexdigest()
        if sums.get(file.name) != h:
            print(f"{file.name}: checksum does not match SHA256SUMS: stopping")
            return 1

    import logging
    from mtkclient.Library.DA.mtk_da_handler import DaHandler
    from mtkclient.Library.mtk_class import Mtk
    from mtkclient.config.mtk_config import MtkConfig
    config = MtkConfig(loglevel=logging.INFO, gui=None, guiprogress=None)
    mtk = Mtk(config=config, loglevel=logging.INFO)
    da = DaHandler(mtk, logging.INFO)
    print("waiting for the Y2: connect it switched off", flush=True)
    mtk = da.connect(mtk, ".")
    if mtk is None:
        print("no connection", flush=True)
        return 1
    mtk = da.configure_da(mtk)
    tmp = HERE / ".readback"

    def read(off: int, n: int) -> bytes:
        """Read n bytes at off. The DA reads whole 1 MB packets (another
        length is refused), and mtkclient's in-memory read stops after the
        first packet, so read whole packets through a file and cut."""
        whole = (n + 0xFFFFF) & ~0xFFFFF
        ok = mtk.daloader.readflash(addr=off, length=whole, filename=str(tmp), parttype="user", display=False)
        data = tmp.read_bytes()[:n] if ok and tmp.exists() else b""
        tmp.unlink(missing_ok=True)
        return data

    for name, file, off, size, kind in rows if not force else ():
        head = read(off, CHECK)
        if len(head) < CHECK:
            print(f"{name}: cannot read {hex(off)}: stopping, nothing written", flush=True)
            return 1
        if kind == "boot":
            ok = head[:8] == b"ANDROID!"
            what = "an Android boot image"
        elif kind == "logo":
            ok = head[:4] == b"\x88\x16\x88X"
            what = "a LOGO container"
        else:
            want = label(file.read_bytes()[:CHECK])
            ok = label(head) == want
            what = f"ext4 labelled {want!r} (found {label(head)!r})"
        print(f"{name} at {hex(off)}: {'ok' if ok else 'NOT'} {what}", flush=True)
        if not ok:
            # Show what lies at the scatter file's (legacy) address too, so a
            # DA that counts addresses the other way is recognised.
            alt = read(off + 8912896, CHECK)
            print(f"  at the scatter address {hex(off + 8912896)}: starts {alt[:8]!r},"
                  f" ext4 label {label(alt)!r}", flush=True)
            print("stopping, nothing written", flush=True)
            return 1
    if force:
        print("forced install: target identity checks skipped", flush=True)
    if check_only:
        print("check only: nothing written", flush=True)
        return 0

    for name, file, off, size, kind in rows:
        print(f"writing {file.name} to {name} ({hex(off)}, {size} bytes)", flush=True)
        if not mtk.daloader.writeflash(addr=off, length=size, filename=str(file), parttype="user"):
            print(f"{name}: write failed", flush=True)
            return 1
        back = read(off, VERIFY)
        if back != file.read_bytes()[:VERIFY]:
            print(f"{name}: read-back differs", flush=True)
            return 1
        print(f"{name}: written and verified", flush=True)
    # Reboot into the new system here. Leaving the download agent resident
    # keeps the player enumerating as the MediaTek preloader, where it looks
    # dead, blocks a fresh BROM handshake and waits for a physical power cycle
    # (2026-12-07). The reset boots the images that were just written.
    print("done: rebooting the player into its new system", flush=True)
    try:
        # ShutDownModes is a nested class inside the download agent's loader,
        # so it cannot be imported by name; shutdown()'s default is NORMAL (0),
        # which reboots into the flashed system instead of parking in the
        # preloader (where the player looks dead and blocks a new handshake).
        mtk.daloader.shutdown()
    except Exception as err:                 # an older client, or a refused reset
        print(f"reboot command failed ({err}); unplug and press Power", flush=True)
        return 1
    print("reboot sent: the player is booting, no replug needed", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
'''

GUIDE = """# {fw_name} for Innioasis Y2 ({platform}): first install

This folder is the {fw_name} first-install image built on Y2Linux {version}{reborn_phrase},
with credits in Settings -> About this player. It {experience}. It contains
{contents}. {owner_key_sentence}{classic_sentence}

What is written: BOOTIMG, RECOVERY, ANDROID (Y2ROOT.img), USRDATA
(Y2DATA.img) and LOGO (logo.bin). Preloader, LK, the partition tables, NVRAM,
calibration, PROTECT and SECCFG are never written.

## Before you flash

- SP Flash Tool v5.2032 with its bundled `MTK_AllInOne_DA.bin`, and a USB cable.
- This folder, including `SHA256SUMS`; verify it first.
- {radio_before}

## SP Flash Tool (Windows/Linux)

Download tab, **Download Only** (never Format All, Firmware Upgrade or Write
Memory). Load one of:

* `MT6582_Android_scatter.txt`: the first install; writes BOOTIMG, RECOVERY,
  ANDROID, LOGO and a fresh USRDATA (erases /data).
* `MT6582_preserve_data_scatter.txt`: later updates; BOOTIMG, ANDROID and LOGO,
  keeping /data (settings, library and installed radio firmware).

Exactly those rows must be ticked; every other row must be unticked. Click
Download, then connect the switched-off Y2.

## Innioasis Updater CE

Drag the zip beside this folder into Innioasis Updater CE's Install Software
screen. The package carries the scatter and image files Updater needs.

## mtkclient

First install (all four partitions, including a fresh USRDATA):

    python3 flash-mtkclient.py /path/to/mtkclient

Update an existing Y2Linux player (keeps /data):

    python3 flash-mtkclient.py /path/to/mtkclient --keep-data

(--keep-data skips USRDATA, like the preserve-data scatter; --check-only
reads and checks the targets without writing.) It works in one connection:
it reads each target first and stops, with nothing written, unless it holds
what that partition holds; every write is read back and compared.

## First start

{first_start} The seed is copied to
`/data/podium` and Iridium's modular overlay is snapshotted into
`/data/iridium/overlay` via `iridium-repair`.

{radio_paragraph}

This exact image was built and checked on the host, not booted here. The
first-boot radio install and the radio's live operation are the remaining
hardware checks; the image does not depend on a later `system.img` transfer.

{ytdlp_paragraph}

{video_paragraph}

{ssh_paragraph}

## Updates

From now on, use the updater in the Iridium menu. A root-only update keeps
/data, including the installed radio files. If an upstream Y2Linux OTA replaces
rootfs components, `iridium-repair` restores Iridium's layer without deleting
upstream tools or new trust keys.

## Recovery

If the first boot stops in the rescue screen, turn the player off and check
that exactly BOOTIMG, RECOVERY, ANDROID and USRDATA were written. Never use
Format All + Download, Firmware Upgrade or Write Memory. The recovery image and
`recovery.md` in this folder are the way back without touching the preloader,
NVRAM or calibration.
"""


def png_size(path: Path) -> tuple[int, int]:
    """Read a PNG's width and height from its IHDR header."""
    with open(path, "rb") as f:
        head = f.read(24)
    if len(head) != 24 or head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        raise SystemExit(f"{path}: not a PNG image")
    return struct.unpack(">II", head[16:24])


def firmware_name(explicit: str | None, label: str | None, single: str,
                  experience: str) -> str:
    """Normalise the Updater software name, defaulting to the package flavour."""
    source = explicit or label or (
        {"reprise": "RepriseOS", "rockbox:ipod6g": "Rockbox 6G", "rockbox": "Rockbox",
         "rockbox:podbox": "PodBox", "rockbox:rockpod": "RockPod",
         "classic": "iPod Classic", "desktop": "Desktop"}
        .get(single, {"reprise": "RepriseOS", "rockbox": "Rockbox",
                     "classic": "iPod Classic", "desktop": "Desktop"}
             .get(single.split(":", 1)[0], single)) if single else
        ("Iridium" if experience == "iridium" else experience))
    name = " ".join(str(source).split())
    if not name:
        raise SystemExit("--fw-name has no letters or digits")
    return name


def sanitize_recovery_doc(out: Path) -> None:
    """Remove upstream interface names from the recovery guide."""
    path = out / "recovery.md"
    if not path.is_file():
        return
    text = path.read_text()
    text = text.replace("root filesystem and the Reborn\nplayer",
                        "root filesystem and the Iridium\ninterface")
    text = text.replace("(Y2Reborn #192)", "(upstream issue #192)")
    text = text.replace("(Reborn draws frames and answers",
                        "(the player interface draws frames and answers")
    if "reborn" in text.lower():
        text = text.replace("Y2Reborn", "Y2Linux").replace("Reborn", "Iridium")
    path.write_text(text)


def write_fw_package(out: Path, *, name: str, version: str, description: str,
                     icon: Path, package_type: str = "Stock", model: str = "Y2") -> None:
    """Write the Updater CE metadata and icon beside the scatter and images."""
    def one_line(text: str) -> str:
        return " ".join(str(text).split())

    values = {"name": one_line(name), "version": one_line(version),
              "model": one_line(model), "type": one_line(package_type),
              "description": one_line(description)}
    empty = [key for key, value in values.items() if not value]
    if empty:
        raise SystemExit("fw_package.ini is missing: " + ", ".join(empty))
    if not icon.is_file():
        raise SystemExit(f"updater icon {icon} is missing")
    width, height = png_size(icon)
    if width != height or width < 256:
        raise SystemExit(f"updater icon {icon} is {width}x{height}, expected a square PNG")
    (out / "fw_package.ini").write_text(
        "[fw_package]\n" + "".join(f"{key} = {value}\n" for key, value in values.items()))
    shutil.copyfile(icon, out / "updater.png")


def write_splash(stage: Path, source: Path) -> None:
    """Convert a 4:3 240p-360p image into the panel's raw boot splash.

    The front end reads /data/podium/splash.fb as 480x360 little-endian BGRA,
    the same byte order the panel takes, so the image is scaled here instead of
    decoding a PNG in C. The source must be 4:3 within a pixel and 240-360
    lines tall; larger 4:3 images are scaled down, never cropped. The original
    is kept beside the raw frame for the owner. Pillow is imported only when a
    splash is requested, so every other build needs no extra dependency.
    """
    try:
        from PIL import Image
    except ImportError as exc:      # the message names the one optional package
        raise SystemExit("a splash image needs Pillow: python3 -m pip install pillow") from exc
    with Image.open(source) as im:
        w, h = im.size
        if abs(w * 3 - h * 4) > 4 or not 240 <= h <= 360:
            raise SystemExit(f"{source}: {w}x{h} is not a 4:3 image 240-360 lines tall")
        frame = im.convert("RGB").resize((PANEL_WIDTH, PANEL_HEIGHT), Image.LANCZOS)
    r, g, b = frame.split()
    alpha = Image.new("L", frame.size, 255)
    bgra = Image.merge("RGBA", (b, g, r, alpha)).tobytes()
    dst = stage / "data/podium/splash.fb"
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(bgra)
    (stage / "data/podium/splash.png").write_bytes(source.read_bytes())


def stage_experience(stage: Path, *, single: str, label: str | None, systems: str,
                     desktop: bool, reborn: bool, splash: bool,
                     features: dict[str, bool] | None = None) -> None:
    """Write the experience contract the selector reads at boot.

    The     file is key=value lines. Missing keys keep the full Iridium behaviour,
    so a package without it is unchanged. `single` names the system to boot
    straight into; the selector then offers that one entry, worded "Restart
    <label>", instead of a system picker. `systems` is a comma list of allowed
    modes: a mode matches whole or as the prefix before ':', which is how a
    package hides a system it did not stage an image for. A lone `single`
    narrows that list to its own mode, so the documented flag cannot leave a
    picker behind. `desktop=no` also removes the desktop and VNC rows from
    Settings. The file is a default the owner can edit on the player; the
    next boot reads it.

    `features` adds one yes/no line per build feature (remote, packages,
    youtube, wireless). `remote=no` seals the firmware: podium-flags never
    starts SSH, whatever flag files are present, and Settings shows no SSH or
    VNC rows. The other keys only remove menu rows.
    """
    if single and not systems:
        systems = single
    path = stage / EXPERIENCE_FILE
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = ["# Written by the package builder. Edit on the player; read at boot."]
    if single:
        lines.append(f"single={single}")
    if label:
        lines.append(f"label={label}")
    if systems:
        lines.append(f"systems={systems}")
    lines.append(f"desktop={'yes' if desktop else 'no'}")
    lines.append(f"reborn={'yes' if reborn else 'no'}")
    for key, on in (features or {}).items():
        lines.append(f"{key}={'yes' if on else 'no'}")
    if splash:
        lines.append(f"splash=splash.fb")
    path.write_text("\n".join(lines) + "\n")
    path.chmod(0o644)


def main() -> int:
    """Build the package folder and zip; see the module docstring."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--release", required=True, type=Path, help="unpacked Y2Linux first-install folder")
    ap.add_argument("--ipsw", type=Path)
    ap.add_argument("--rockbox", type=Path)
    ap.add_argument("--seed-dir", type=Path, help="pre-extracted podium seed directory (replaces --ipsw/--rockbox)")
    ap.add_argument("--rockbox-build", action="append", metavar="ID=ZIP[=LABEL|DESCRIPTION]",
                    help="another Rockbox build for the selector (repeatable)")
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--no-zip", action="store_true")
    ap.add_argument("--key", default="~/.ssh/y2_ed25519",
                    help="the owner's SSH key; its .pub is installed when the player has none")
    ap.add_argument("--no-owner-key", action="store_true",
                    help="public release: install no SSH key (owners add their own later)")
    ap.add_argument("--ssh-on", action="store_true",
                    help="keep SSH enabled on first boot (default: off, with the removable ssh_no flag)")
    ap.add_argument("--wifi-ssh-guest", action="store_true",
                    help="keep Wi-Fi SSH up while a vPod guest owns USB (implied by "
                         "--ssh-on; on an SSH-off image this stages the preference for "
                         "when the owner enables SSH)")
    ap.add_argument("--radio-firmware", type=Path, metavar="SYSTEM_IMG_OR_DIR",
                    help="the stock Innioasis system.img, or a directory of reviewed radio "
                         "files with SHA256SUMS; defaults to firmware/.cache/radiofw")
    ap.add_argument("--no-radio-firmware", action="store_true",
                    help="override the requirement that staged /data/podium/radiofw verify cleanly")
    ap.add_argument("--desktop-root", type=Path, metavar="TAR",
                    help="the Iridium desktop's root (a tar of ./desktop with numeric owners): "
                         "Y2ROOT.img carries /usr/share and libLLVM under /opt/iridium/desktop-ro, "
                         "and Y2DATA.img carries the writable rest at /data/iridium/desktop")
    ap.add_argument("--iridium-revision", type=int, default=1, metavar="N",
                    help="Iridium's revision on this Y2Linux release (1-99): the update "
                         "sequence is the release's plus N, so raise it for every build "
                         "published on the same Y2Linux release")
    ap.add_argument("--update-key", type=Path, metavar="PRIVATE_KEY",
                    help="also sign the over-the-air package (beside the folder, -update) "
                         "with Iridium's release key, for Reborn's Check for Updates")
    ap.add_argument("--update-notes", default="", help="short notes shown with the update")
    ap.add_argument("--youtube-oauth", type=Path, metavar="JSON",
                    help="owner OAuth 2.0 client JSON staged at data/podium/youtube-oauth.json (0600)")
    ap.add_argument("--experience", choices=sorted(EXPERIENCE_PRESETS), default="iridium",
                    help="target experience; a preset fills the defaults below (default: iridium)")
    ap.add_argument("--single", metavar="MODE",
                    help="boot straight into MODE (ipod, rockbox, rockbox:<id>, desktop, linux); "
                         "the menu then offers only 'Restart <label>'")
    ap.add_argument("--label", metavar="TEXT",
                    help="name shown on the Restart row and the boot splash")
    ap.add_argument("--systems", metavar="LIST",
                    help="comma list of modes this package may start (default: all installed)")
    ap.add_argument("--default-mode", metavar="MODE",
                    help="seed /data/podium/mode with MODE and turn on Start last system at "
                         "power-on; the first start uses MODE, later starts use the last guest")
    ap.add_argument("--no-desktop", action="store_true",
                    help="hide and do not stage the Linux desktop (no VNC settings either)")
    ap.add_argument("--no-reborn", action="store_true", help="hide Reborn from the selector")
    remote = ap.add_mutually_exclusive_group()
    remote.add_argument("--no-remote", action="store_true",
                        help="seal the firmware: SSH and VNC can never be turned on, and no "
                             "SSH key is installed (default for the ipod and rockbox presets)")
    remote.add_argument("--remote", action="store_true",
                        help="allow SSH and VNC even with a preset that seals them")
    ap.add_argument("--no-packages", action="store_true",
                    help="hide the desktop's package keeper (default for ipod and rockbox)")
    ap.add_argument("--no-youtube", action="store_true",
                    help="hide the YouTube downloader")
    ap.add_argument("--no-wireless-audio", action="store_true",
                    help="hide AirPlay/DLNA/Cast audio streaming")
    ap.add_argument("--no-experience", action="store_true",
                    help="stage no experience contract (the legacy full-Iridium behaviour)")
    ap.add_argument("--splash", type=Path, metavar="IMAGE",
                    help="a 4:3 240p-360p image shown until the packaged system boots")
    ap.add_argument("--osos", type=Path, metavar="FILE",
                    help="a decrypted, unpacked iPod OS image (0xFF byte 0x01) for a firmware porter")
    ap.add_argument("--firmware", type=Path, metavar="FILE",
                    help="the matching unpacked iPod firmware image, with --osos")
    ap.add_argument("--identity", metavar="NAME",
                    help="identity written for an unpacked firmware (default: detected from it)")
    ap.add_argument("--classic-reprise", type=Path, metavar="FILE",
                    default=CLASSIC_INPUTS / "reprise.bin",
                    help="the Reprise body for the iPod Classic 2.0.5 guest: staged as "
                         "/data/podium/guest/classic/reprise.bin so the selector offers it "
                         "at the first boot (default: the tracked body)")
    ap.add_argument("--classic-osos", type=Path, metavar="FILE",
                    default=CLASSIC_INPUTS / "osos.bin",
                    help="Apple's decrypted 2.0.5 OS image: staged beside the CFW body so "
                         "the runtime can run retail OS too (default: the tracked image)")
    ap.add_argument("--no-classic-osos", action="store_true",
                    help="do not stage Apple's stock Classic 2.0.5 body (single-firmware RepriseOS images)")
    ap.add_argument("--classic-rvx", type=Path, default=None, metavar="DIR",
                    help="RepriseOS .rvx extensions to seed for the Classic guest "
                         "(default: the tracked release set)")
    ap.add_argument("--classic-version", type=Path, default=CLASSIC_INPUTS / "REPRISE-VERSION",
                    metavar="FILE",
                    help="RepriseOS release metadata staged as "
                         "/data/podium/guest/classic/REPRISE-VERSION (default: the tracked marker)")
    ap.add_argument("--classic-view", type=Path, metavar="DIR",
                    help="the owner's Classic library view directory (classic-view.img, "
                         "classic-view.size, classic.extents) staged at "
                         "/data/podium/classic-view/real/ so the guest boots the microSD vPod drive")
    ap.add_argument("--classic-fw", type=Path, metavar="FILE", default=CLASSIC_FW_CACHE,
                    help="the iPod Classic 2.0.5 firmware partition (its fonts and resources), "
                         f"staged at /{CLASSIC_FW_PATH}; required for a package that starts "
                         "RepriseOS or the iPod Classic (default: the file "
                         "tools/fetch-classic-firmware keeps)")
    ap.add_argument("--classic-rockbox", type=Path, metavar="ZIP",
                    default=CLASSIC_ROCKBOX_INPUTS["ipod6g"],
                    help="the Rockbox 4.0 build for the iPod Classic 6G: staged as "
                         "/data/podium/rb/ipod6g (template .rockbox) and, when "
                         "default, the drive's /.rockbox (default: the fetched cache copy)")
    ap.add_argument("--classic-podbox", type=Path, metavar="ZIP",
                    default=CLASSIC_ROCKBOX_INPUTS["podbox"],
                    help="PodBox's Rockbox build for the iPod Classic 6G: staged as "
                         "/data/podium/rb/podbox (template .rockbox), off the drive "
                         "unless selected (default: the fetched cache copy)")
    ap.add_argument("--classic-rockpod", type=Path, metavar="ZIP",
                    default=CLASSIC_ROCKBOX_INPUTS["rockpod"],
                    help="RockPod's Rockbox build for the iPod Classic 6G: staged as "
                         "/data/podium/rb/rockpod (template .rockbox), off the drive "
                         "unless selected (default: the fetched cache copy)")
    ap.add_argument("--package-name", metavar="NAME",
                    help="folder and zip name (default: derived from the release); useful for a "
                         "firmware package that is not called Iridium")
    ap.add_argument("--fw-name", metavar="TEXT",
                    help="software name shown by Innioasis Updater CE (default: --label, the "
                         "single system, or Iridium)")
    ap.add_argument("--fw-description", default="", metavar="TEXT",
                    help="description shown by Innioasis Updater CE (default: from the package contents)")
    ap.add_argument("--fw-type", default="Stock", metavar="TEXT",
                    help="hardware type shown by Innioasis Updater CE (default: Stock)")
    ap.add_argument("--updater-icon", type=Path, metavar="PNG",
                    help="square PNG copied to updater.png (default: the built-in icon for this flavour)")
    args = ap.parse_args()
    if args.classic_view and not args.classic_view.is_dir():
        ap.error(f"--classic-view {args.classic_view} is not a directory")
    if args.updater_icon and not args.updater_icon.is_file():
        ap.error(f"--updater-icon {args.updater_icon} is not a file")
    preset = EXPERIENCE_PRESETS[args.experience]
    single = args.single or preset.get("single", "")
    systems = args.systems or preset.get("systems", "")
    default_mode = args.default_mode or preset.get("default_mode", "")
    if single and not systems:
        systems = single
    # The full build and the single-firmware spins carry the Classic firmware
    # set only. Ignore Video inputs (CI passes the shared Rockbox zip to every
    # preset). The base itself is never filtered by experience: every preset
    # stages every Classic firmware, fork and extension so a player can switch
    # flavour or re-onboard offline.
    classic_only = args.experience == "iridium" or args.experience in FIRMWARE_PRESET_SLUGS
    if classic_only:
        args.ipsw = None
        args.rockbox = None
        args.rockbox_build = []
        args.osos = None
        args.firmware = None
        if args.seed_dir:
            ap.error(f"--experience {args.experience} stages Classic firmwares only: "
                     "use --classic-* inputs, not --seed-dir")
    if args.no_classic_osos:
        args.classic_osos = None
    # The desktop files are staged whenever a root is given, for every
    # experience. The contract's desktop key only says whether this experience
    # exposes the Desktop row, VNC settings and package keeper; presets with
    # no_desktop hide them even when the files are present, unless the caller
    # explicitly asks for desktop in --systems.
    desktop_root = None if args.no_desktop else args.desktop_root
    desktop = desktop_root is not None
    if preset.get("no_desktop", False) and desktop:
        wanted = {m.strip().split(":", 1)[0] for m in (args.systems or "").split(",")}
        if "desktop" not in wanted:
            desktop = False
    if not desktop and systems:
        systems = ",".join(m.strip() for m in systems.split(",") if m.strip() != "desktop")
    reborn = not (args.no_reborn or preset.get("no_reborn", False))
    remote_ok = args.remote or not (args.no_remote or preset.get("no_remote", False))
    features = {
        "remote": remote_ok,
        "packages": desktop and not (args.no_packages or preset.get("no_packages", False)),
        "youtube": not (args.no_youtube or preset.get("no_youtube", False)),
        "wireless": not args.no_wireless_audio,
    }
    if not remote_ok and (args.ssh_on or args.wifi_ssh_guest):
        ap.error("--ssh-on/--wifi-ssh-guest need remote access: drop --no-remote "
                 "(or pass --remote with this preset)")
    if not remote_ok and args.no_experience:
        ap.error("a sealed firmware needs its experience contract: drop --no-experience")
    if not features["youtube"] and args.youtube_oauth:
        ap.error("--youtube-oauth with --no-youtube stages a credential nothing uses")
    ssh_on = remote_ok and (args.ssh_on or preset.get("ssh_on", False))
    # A guest owns the USB port, so its session has no USB SSH. An image that
    # keeps SSH on therefore also keeps the independent Wi-Fi listener up
    # during a guest; an SSH-off image stays off unless the caller asks.
    wifi_ssh_guest = stage_wifi_guest(
        ssh_on, args.wifi_ssh_guest or preset.get("wifi_ssh_guest", False))
    unpacked = bool(args.osos or args.firmware)
    if unpacked != bool(args.osos and args.firmware):
        ap.error("--osos and --firmware go together")
    # Every package carries the same complete Classic base. A missing piece is
    # refused instead of shipping a package that cannot switch experience.
    base_problems = []
    if not (args.classic_reprise and args.classic_reprise.is_file()):
        base_problems.append(f"RepriseOS body: {args.classic_reprise} "
                             "(pass --classic-reprise FILE)")
    if args.classic_osos is not None and not args.classic_osos.is_file():
        base_problems.append(f"Classic 2.0.5 OS image: {args.classic_osos} "
                             "(pass --classic-osos FILE)")
    for fid, zpath, flag in (("ipod6g", args.classic_rockbox, "--classic-rockbox"),
                             ("podbox", args.classic_podbox, "--classic-podbox"),
                             ("rockpod", args.classic_rockpod, "--classic-rockpod")):
        if not (zpath and zpath.is_file()):
            base_problems.append(
                f"{CLASSIC_ROCKBOX_FORKS[fid][0]} build: {zpath} "
                f"(pass {flag} ZIP, or run tools/fetch-first-install-inputs)")
    if base_problems:
        ap.error("the shared firmware base is incomplete: " + "; ".join(base_problems))
    classic_builds = []
    for fid, zpath in (("ipod6g", args.classic_rockbox), ("podbox", args.classic_podbox),
                       ("rockpod", args.classic_rockpod)):
        rb_name, rb_detail, rb_url = CLASSIC_ROCKBOX_FORKS[fid]
        classic_builds.append((fid, zpath.resolve(), rb_name, rb_detail, rb_url))
    default_build = single[8:] if single.startswith("rockbox:") else ""
    if default_build not in {b[0] for b in classic_builds}:
        default_build = "ipod6g" if any(b[0] == "ipod6g" for b in classic_builds) else (
            classic_builds[0][0] if classic_builds else "")
    problem = classic_firmware_error(args.classic_fw)
    if problem:
        ap.error(problem)
    fw_name = firmware_name(args.fw_name, args.label, single, args.experience)

    release = args.release.resolve()
    # Iridium-<version>-first-flash: handle both Y2Linux-*-first-install and
    # re-packaging an earlier Iridium-*-rN-first-flash input folder cleanly.
    name = re.sub(r"-r\d+-first-flash$", f"-r{args.iridium_revision}-first-flash", release.name)
    name = name.replace("Y2Linux-", "Iridium-").replace(
        "-first-install", f"-r{args.iridium_revision}-first-flash")
    if name == release.name:
        name += f"-r{args.iridium_revision}-first-flash"
    if args.package_name:
        # A porter's package is not "Iridium"; keep the name safe for a folder
        # and a zip, and refuse one that sanitises to nothing.
        name = re.sub(r"[^A-Za-z0-9._-]+", "-", args.package_name).strip("-.")
        if not name:
            raise SystemExit("--package-name has no letters or digits")
    elif args.experience in FIRMWARE_PRESET_SLUGS:
        # One firmware per first-install package: name the folder and zip after
        # the firmware it boots, not after the shared Y2Linux release.
        suffix = name.split("-", 1)[1] if "-" in name else name
        name = f"{FIRMWARE_PRESET_SLUGS[args.experience]}-{suffix}"
    out_root = args.out.resolve()
    out_root.mkdir(parents=True, exist_ok=True)
    final_out = out_root / name
    final_zip = out_root / (name + ".zip")
    if final_out.exists():
        raise SystemExit(f"{final_out} exists: remove it first")
    if final_zip.exists():
        raise SystemExit(f"{final_zip} exists: remove it first")
    # Build in a hidden sibling.  The folder and ZIP only receive their real
    # names after boot_image_check has accepted every byte, so a failed
    # verification cannot leave something a user might flash.
    staging = Path(tempfile.mkdtemp(prefix=f".{name}.building-", dir=out_root))
    out = staging / name
    published = False

    def _discard_staging() -> None:
        if not published:
            shutil.rmtree(staging, ignore_errors=True)

    atexit.register(_discard_staging)

    starts = check_release(release)
    manifest = json.loads((release / "manifest.json").read_text())
    version = manifest.get("release_version", "unknown")

    inst = load_installer()
    missing = [str(src) for src, _, _ in inst.BUILT if not src.exists()]
    if missing:
        raise SystemExit("not built yet: " + ", ".join(missing))
    # A module built for another kernel is refused at insmod ("version magic"),
    # which silently lost the guest's USB bridge and the vPod drive (2026-12-06).
    kver = manifest["kernel_version"]
    stale = [str(src) for src, _, _ in inst.BUILT if src.suffix == ".ko"
             and f"vermagic={kver} ".encode() not in src.read_bytes()]
    if stale:
        raise SystemExit(f"kernel modules not built for {kver} "
                         "(poc/kmod/kernel/build-modules.sh): " + ", ".join(stale))

    shutil.copytree(release, out)
    sanitize_recovery_doc(out)
    write_logo_image(out, single)
    for scatter_name in ("MT6582_Android_scatter.txt", "MT6582_preserve_data_scatter.txt"):
        enable_logo_scatter(out / scatter_name)
    # The Y2 kernel's command line ships user_debug=31, which makes every
    # guest trap (the runtime's normal entry path) print a full kernel report
    # and costs about 155 us instead of 4 us. New images must carry
    # user_debug=0 in the appended device tree so even the first boot after a
    # first-flash runs at full speed. The patch keeps the token length and
    # recomputes the boot-image SHA-1; boot_image_check accepts only this
    # exact kernel change.
    bootimg = out / IMAGES["BOOTIMG"]
    bootimg_tmp = out / ("." + bootimg.name + ".user-debug")
    subprocess.run([sys.executable, str(HERE / "poc" / "patch-boot-cmdline.py"),
                    str(bootimg), str(bootimg_tmp), "user_debug=31", "user_debug=0 "],
                   check=True)
    os.replace(bootimg_tmp, bootimg)
    owner_key_staged = False
    yt_dlp_staged = False
    has_video_guest = False
    has_rockbox = False
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp) / "stage"
        if args.seed_dir:
            inst.stage_from_seed(stage, args.seed_dir)
        else:
            if args.ipsw:
                osos, firmware = inst.from_ipsw(args.ipsw)
            elif unpacked:
                osos = args.osos.read_bytes()
                firmware = args.firmware.read_bytes()
            else:
                osos = firmware = None
            if osos is not None and firmware is not None:
                inst.put(stage, "data/podium/guest/osos.bin", osos, 0o644)
                inst.put(stage, "data/podium/guest/firmware.bin", firmware, 0o644)
                identity = args.identity or inst.detect_ipsw_identity(firmware)
                inst.put(stage, "data/podium/guest/identity",
                         f"{identity}\n".encode(), 0o644)
            if args.rockbox:
                inst.put(stage, "data/podium/rb/rockbox.bin",
                         inst.from_rockbox(args.rockbox, stage), 0o644)
        inst.stage_rockbox_builds(stage, args.rockbox_build)
        for src, rel, mode in inst.staged_files():
            inst.put(stage, rel, src.read_bytes(), mode)
        # Present the microphone accessory from the first boot so the iPod
        # software always offers Voice Memos. The owner can still withdraw it
        # from the menu; the seed keeps their later choice on updates.
        inst.put(stage, "data/podium/accessory/mic", b"on\n", 0o644)
        has_video_guest = ((stage / "data/podium/guest/osos.bin").is_file()
                           or (stage / "data/podium/guest/firmware.bin").is_file())
        has_rockbox = (stage / "data/podium/rb/rockbox.bin").is_file()
        yt_dlp_staged = (stage / "data/podium/bin/yt-dlp").is_file()
        podium_video_staged = (stage / "data/podium/bin/podium-video").is_file()
        # Every Classic guest plays its movies through the host helper. A
        # package built without it leaves the movie plane as uninitialised
        # memory (green garbage) and gives movie audio no rate. Refuse to
        # publish such an image instead of silently skipping the helper.
        classic_guest = bool(args.classic_reprise or args.classic_osos or classic_builds or
                             args.classic_view or has_video_guest or has_rockbox)
        if classic_guest and not podium_video_staged:
            raise SystemExit(
                "the video decoder helper is missing: put podium-video at "
                "firmware/.cache/video/podium-video before building a package with a guest")
        if args.splash:
            write_splash(stage, args.splash)
        if not args.no_experience:
            stage_experience(stage, single=single, label=args.label, systems=systems,
                             desktop=desktop, reborn=reborn,
                             splash=bool(args.splash), features=features)
        if default_mode:
            # First-boot default for a package flavour: the selector reads the
            # seeded mode and autoboot files, then keeps the owner's later
            # guest choice in the same mode file.
            inst.put(stage, "data/podium/mode", default_mode.encode(), 0o644)
            inst.put(stage, "data/podium/autoboot", b"", 0o644)
        pub_key = Path(__file__).resolve().parent / "iridium-release.pub"
        if pub_key.is_file():
            inst.put(stage, "usr/share/podium/iridium-release.pub", pub_key.read_bytes(), 0o644)
        # The image redistributes other people's code (the GPL-2.0 runner,
        # RepriseOS, Rockbox, the kernel), and their licences require the
        # licence texts and credits to travel with the binaries. Settings >
        # About this player points at this folder.
        for doc in sorted((HERE.parent / "licenses").iterdir()):
            if doc.is_file():
                inst.put(stage, f"usr/share/podium/licenses/{doc.name}", doc.read_bytes(), 0o644)
        # A public package carries nobody's key, and a sealed one has no SSH to
        # use it with.
        if not args.no_owner_key and remote_ok:
            inst.stage_owner_key(stage, args.key)
        owner_key_staged = (stage / "usr/share/podium/owner_key.pub").is_file()
        # SSH is off by default. The flag is a normal file on the card/disk, so
        # it can be removed over MTP or disk mode when a developer needs SSH.
        if ssh_on:
            inst.put(stage, "usr/share/podium/ssh_on", b"", 0o644)
        else:
            inst.put(stage, "data/podium/flags/manual/ssh_no", b"", 0o644)
        # A guest owns the USB port, so its session has no USB SSH. Wi-Fi SSH
        # during a guest is a developer aid (watching a sync or debugging a
        # firmware that holds the port); a regular player leaves it off and
        # can turn it on in Settings > Wi-Fi SSH in iPod.
        wifi_guest_path = stage / "data/podium/flags/manual/wifi_ssh_guest"
        if wifi_ssh_guest:
            inst.put(stage, "data/podium/flags/manual/wifi_ssh_guest", b"", 0o644)
        elif wifi_guest_path.exists():
            wifi_guest_path.unlink()
        radio_source = args.radio_firmware
        if radio_source is None and RADIO_CACHE.is_dir():
            radio_source = RADIO_CACHE
            print(f"radio firmware: using {RADIO_CACHE}")
        if radio_source is None and args.seed_dir and (args.seed_dir / "radiofw").is_dir():
            radio_source = args.seed_dir / "radiofw"
        if radio_source is None:
            raise SystemExit("radio firmware is required: pass --radio-firmware or populate "
                             f"{RADIO_CACHE}")
        inst.stage_radio_firmware(stage, radio_source)
        # Wi-Fi, Bluetooth, and FM must come up on first boot without requiring a
        # separate system.img transfer; require verified radiofw unless overridden.
        radio_files: dict[str, bytes] = {}
        rfw_sums = stage / "data/podium/radiofw/SHA256SUMS"
        if not rfw_sums.is_file():
            if not args.no_radio_firmware:
                raise SystemExit(
                    "radio firmware missing in stage/data/podium/radiofw "
                    "(pass --radio-firmware SYSTEM_IMG, use a seed with radiofw, or --no-radio-firmware)")
            print("warning: building package WITHOUT radio firmware (--no-radio-firmware)", file=sys.stderr)
        else:
            rfw_dir = rfw_sums.parent
            for line in rfw_sums.read_text().splitlines():
                line = line.strip()
                if not line:
                    continue
                digest, fname = line.split(None, 1)
                fname = fname.lstrip("*").strip()
                fpath = rfw_dir / fname
                if not fpath.is_file() or sha256(fpath) != digest:
                    raise SystemExit(f"radio firmware verification failed: {fpath}")
                radio_files[fname] = fpath.read_bytes()
            print("radiofw: SHA256SUMS verified")
        if args.youtube_oauth:
            inst.put(stage, "data/podium/youtube-oauth.json",
                     args.youtube_oauth.read_bytes(), 0o600)
        if desktop_root:
            ro_files = stage_desktop_ro(stage, desktop_root.resolve())
            print(f"desktop system-image split: {ro_files} files in /{DESKTOP_RO_DIR}")
        # A Classic-capable image must seed the same captured identity the
        # data image carries, or the first-boot seed copy replaces it again.
        if (args.classic_reprise or args.classic_osos or classic_builds or
                args.classic_view):
            ident = HERE / "guest" / "classic-2.0.5" / "identity"
            if (ident / "real-identity.env").is_file():
                inst.put(stage, "data/podium/guest/identity", b"real\n", 0o644)
        if args.classic_fw:
            inst.put(stage, CLASSIC_FW_PATH, args.classic_fw.read_bytes(), 0o644)
        h = hashlib.sha256()
        for p in sorted(stage.rglob("*")):
            if p.is_file():
                h.update(p.relative_to(stage).as_posix().encode() + p.read_bytes())
        stamp = f"vpod-{h.hexdigest()[:16]}"
        # A package with one iPod in it looks like that iPod from the first
        # frame: the Apple logo and a status line. The full Iridium build
        # keeps its own wordmark first.
        # Child packages show the Apple logo. Full shows the Iridium wordmark
        # on the same sky, until a Classic guest starts.
        splash_bin = HERE / "poc" / ("iridium-splash" if single else "iridium-splash-full")
        if not splash_bin.is_file():
            raise SystemExit(f"not built yet: {splash_bin}")
        splash = splash_bin.read_bytes()
        n = inject(out / "Y2ROOT.img", stage, stamp, splash)
        subprocess.run(["debugfs", "-w", "-R", 'rm "/usr/bin/iridium-splash"',
                        str(out / "Y2ROOT.img")], capture_output=True)
        debugfs(out / "Y2ROOT.img",
                f'write "{splash_bin}" "/usr/bin/iridium-splash"\n'
                'sif "/usr/bin/iridium-splash" mode 0100755\n'
                'sif "/usr/bin/iridium-splash" uid 0\n'
                'sif "/usr/bin/iridium-splash" gid 0\n')
        charger = HERE / "poc/iridium-offline-charge"
        if not charger.is_file():
            raise SystemExit(f"not built yet: {charger}")

    # Iridium's update channel, trust list and sequence, in the system image
    # and in the boot and recovery images' initramfs (iridium_channel.py).
    import iridium_channel
    base = json.loads(iridium_channel.debugfs_cat(out / "Y2ROOT.img", iridium_channel.VERSIONS))
    seq = iridium_channel.sequence(base["update_sequence"], args.iridium_revision)
    iversion = f"{version}-iridium.{args.iridium_revision}"
    versions = iridium_channel.apply_root(out / "Y2ROOT.img", seq, iversion)
    sizes = {r["partition_name"]: int(r["partition_size"], 16)
             for r in scatter_rows(release / "MT6582_Android_scatter.txt")}
    for part in ("BOOTIMG", "RECOVERY"):
        iridium_channel.patch_boot(out / IMAGES[part], seq, sizes[part], splash)
    # The boot image is rebuilt above; refuse to publish it if the slow trap
    # path came back or the fast command line was lost.
    boot_bytes = (out / IMAGES["BOOTIMG"]).read_bytes()
    if b"user_debug=31" in boot_bytes or b"user_debug=0 " not in boot_bytes:
        raise SystemExit("BOOTIMG still carries user_debug=31 (or lost user_debug=0); refusing the package")
    print(f"update channel: {iversion}, sequence {seq}")

    r = subprocess.run(["e2fsck", "-fn", str(out / "Y2ROOT.img")], capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit("the system image does not check clean:\n" + r.stdout[-2000:])
    if args.classic_fw:
        with tempfile.TemporaryDirectory() as tmp:
            copy = Path(tmp) / "fw"
            subprocess.run(["debugfs", "-R", f'dump "/{CLASSIC_FW_PATH}" "{copy}"',
                            str(out / "Y2ROOT.img")], capture_output=True)
            if not copy.is_file() or sha256(copy) != sha256(args.classic_fw):
                raise SystemExit("the system image does not hold the whole iPod Classic firmware "
                                 "partition; without it no iPod starts")
        print(f"iPod Classic firmware partition: /{CLASSIC_FW_PATH}, read back whole")

    # The desktop goes into the data image, so it is there at the first boot.
    data_note = None
    if desktop_root:
        import iridium_data
        a, b = iridium_data.build(
            release / "Y2DATA.img", desktop_root.resolve(), out / "Y2DATA.img",
            iridium_data.DESKTOP_RO_PATHS)
        data_note = (f"{b} desktop entries at /data/iridium/desktop; "
                     f"/usr/share and libLLVM in the system image")
        print(f"Y2DATA.img: {a} release entries + {data_note}")

    if radio_files:
        install_radio_firmware(out / "Y2DATA.img", radio_files)
        print(f"Y2DATA.img: {len(radio_files)} radio files at /data/firmware/mt6582")

    # The Classic guests go in the data image directly: they are too large for
    # the system image's seed, and /data is where the runtime reads them.
    classic_note = None
    classic_reprise = args.classic_reprise if args.classic_reprise and args.classic_reprise.is_file() else None
    classic_osos = args.classic_osos if args.classic_osos and args.classic_osos.is_file() else None
    classic_version = args.classic_version if args.classic_version and args.classic_version.is_file() else None
    classic_view = args.classic_view.resolve() if args.classic_view else None
    # One owner for the tracked extension set: the disk tool's DEFAULT_RVX.
    # It seeds every package, whatever the experience, as part of the base.
    if args.classic_rvx is None:
        spec = importlib.util.spec_from_file_location(
            "make_firmware_disk", HERE.parent / "tools" / "make-firmware-disk.py")
        mkdisk = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mkdisk)
        args.classic_rvx = mkdisk.DEFAULT_RVX
    classic_rvx = args.classic_rvx if args.classic_rvx and args.classic_rvx.is_dir() else None
    if classic_reprise or classic_osos or classic_builds or classic_view:
        staged = install_classic_guest(out / "Y2DATA.img", inst,
                                       classic_reprise.resolve() if classic_reprise else None,
                                       classic_builds,
                                       classic_osos.resolve() if classic_osos else None,
                                       classic_rvx.resolve() if classic_rvx else None,
                                       classic_version.resolve() if classic_version else None,
                                       classic_view, default_build)
        classic_note = "; ".join(staged)
        print(f"Y2DATA.img: {classic_note}")
        r = subprocess.run(["e2fsck", "-fn", str(out / "Y2DATA.img")], capture_output=True, text=True)
        if r.returncode != 0:
            raise SystemExit("the data image does not check clean:\n" + r.stdout[-2000:])

    # The repacked images differ in both digest and length from the release
    # manifest.  Update every record a flasher may read, including the
    # top-level recovery entry; a stale length truncates a boot image's
    # ramdisk and leaves the player at its splash.
    m = json.loads((out / "manifest.json").read_text())
    changed = [IMAGES[part] for part in ("ANDROID", "BOOTIMG", "RECOVERY")]
    if data_note or radio_files or classic_note:
        changed.append(IMAGES["USRDATA"])
    for filename in changed:
        sync_manifest_image(m, out, filename)
    m["vpod"] = {"stamp": stamp, "files": n, "built": datetime.date.today().isoformat(),
                 "note": "system image carries the vPod; for the owner's own player"}
    m["iridium"] = {"release_version": iversion, "update_sequence": seq,
                    "update_channel": iridium_channel.CHANNEL_URL}
    if data_note:
        m["iridium"]["desktop"] = data_note
    if classic_note:
        m["classic"] = {"note": classic_note}
        m["iridium"]["classic"] = classic_note
    (out / "manifest.json").write_text(json.dumps(m, indent=2) + "\n")

    rows = []
    for part, f in list(IMAGES.items()) + [("LOGO", LOGO_IMAGE)]:
        kind = "boot" if part in ("BOOTIMG", "RECOVERY") else "logo" if part == "LOGO" else "ext4"
        size = (out / f).stat().st_size
        rows.append(f"{part} {f} {hex(starts[part])} {hex(size)} {kind}")
    (out / "flash-mtkclient.py").write_text(MTKCLIENT.replace("%ROWS%", "\n".join(rows)))
    platform = "built on Y2Linux & Reborn" if reborn else "built on Y2Linux"
    reborn_phrase = " and including Reborn" if reborn else ""
    classic_staged = bool(classic_reprise or classic_osos or classic_builds or
                          classic_view)
    contents_parts = []
    if has_video_guest or has_rockbox:
        contents_parts.append("the vPod compatibility layer (the 5.5G iPod software and Rockbox)")
    elif classic_staged:
        contents_parts.append("the vPod compatibility layer")
    if desktop:
        contents_parts.append("the Iridium desktop")
    if reborn:
        contents_parts.append("the Reborn interface")
    if radio_files:
        contents_parts.append("the reviewed radio firmware")
    if yt_dlp_staged:
        contents_parts.append("the verified ARM `yt-dlp`")
    if len(contents_parts) > 1:
        contents = ", ".join(contents_parts[:-1]) + " and " + contents_parts[-1]
    elif contents_parts:
        contents = contents_parts[0]
    else:
        contents = "the vPod components"
    owner_key_sentence = ("It contains the owner's SSH public key. " if owner_key_staged
                          else "It contains no owner SSH key. ")
    rb_names = [b[2] for b in classic_builds]
    rb_labels_text = (", ".join(rb_names[:-1]) + (" and " if len(rb_names) > 1 else "") + rb_names[-1]
                      if rb_names else "")
    if classic_staged:
        if classic_reprise and classic_osos and args.experience == "vpod-reprise":
            classic_sentence = ("RepriseOS (built on iPod Classic 2.0.5) is included and boots "
                                "on the Classic machine; Apple's 2.0.5 OS is kept beside it as "
                                "the base RepriseOS is installed and updated from on the player")
        elif classic_reprise and classic_osos:
            classic_sentence = ("RepriseOS and the stock iPod Classic 2.0.5 guest are included "
                                "and boot on the Classic machine")
        elif classic_reprise:
            classic_sentence = ("RepriseOS (built on iPod Classic 2.0.5) is included and boots "
                                "on the Classic machine")
        elif classic_osos:
            classic_sentence = ("The stock iPod Classic 2.0.5 guest is included and boots on "
                                "the Classic machine")
        elif rb_labels_text:
            classic_sentence = (f"The {rb_labels_text} build"
                                f"{'s' if len(classic_builds) > 1 else ''} for the "
                                f"iPod Classic 6G {'are' if len(classic_builds) > 1 else 'is'} "
                                "included.")
        else:
            classic_sentence = ""
        if (classic_reprise or classic_osos) and rb_labels_text:
            classic_sentence += (f"; the selector also offers {rb_labels_text} for the "
                                 "iPod Classic 6G.")
        elif classic_reprise or classic_osos:
            classic_sentence += "."
        if classic_view:
            classic_sentence += (" The owner's Classic library view is staged at "
                                 "`/data/podium/classic-view/real/` so the guest boots the "
                                 "microSD vPod drive.")
    else:
        classic_sentence = ""
    selector_items = []
    if systems:
        labels = {"reprise": "RepriseOS", "classic": "iPod Classic", "ipod": "iPod",
                  "rockbox": "Rockbox",
                  "desktop": "Desktop", "linux": "Linux", "reborn": "Reborn"}
        for mode in systems.split(","):
            base = mode.strip().split(":", 1)[0]
            if not base or (base == "desktop" and not desktop) or (base == "reborn" and not reborn):
                continue
            items = rb_names if base == "rockbox" and rb_names else [labels.get(base, base)]
            for item in items:
                if item not in selector_items:
                    selector_items.append(item)
    else:
        if has_video_guest or has_rockbox:
            selector_items.append("iPod" if has_video_guest else "Rockbox")
        if desktop:
            selector_items.append("Desktop")
        if reborn:
            selector_items.append("Reborn")
    if single:
        first_start = f"The first start boots straight into {fw_name}."
    elif default_mode:
        default_label = {"reprise": "RepriseOS", "classic": "iPod Classic",
                         "rockbox:ipod6g": "Rockbox 6G", "rockbox": "Rockbox"}.get(default_mode, default_mode)
        first_start = (("The boot splash gives way to" if args.splash else "The first start boots")
                       + f" {default_label}. Later starts use the last guest the owner ran "
                         "(Start last system at power-on is on).")
    elif selector_items:
        first_start = (("The boot splash gives way to" if args.splash else "The first start gives way to")
                       + f" the selector ({' / '.join(selector_items)}).")
    else:
        first_start = "The first start opens the Iridium menu."
    if radio_files:
        radio_before = ("Nothing else. No Innioasis firmware package and no `system.img` are needed:\n"
                        "  the reviewed Wi-Fi, Bluetooth and FM files are already in Y2ROOT.img.")
        radio_paragraph = (
            "The same start runs the radio installer. Y2ROOT.img carries the nine reviewed\n"
            "files at `/usr/share/podium/seed/podium/radiofw/` with their `SHA256SUMS`.\n"
            "`S90conduit` copies the folder to `/data/podium/radiofw`, verifies every\n"
            "digest, and runs `y2-platform firmware install`. If that installer is absent\n"
            "it copies the complete set to `/data/firmware/mt6582` and\n"
            "`/data/firmware/mt6582/mt6627/`, then restarts the connectivity service. A\n"
            "mismatched file stops the install rather than leaving a broken radio. No\n"
            "`system.img` copy from a computer is required.")
    else:
        radio_before = "Nothing else. No Innioasis firmware package is needed."
        radio_paragraph = ("This image carries no radio firmware; install the reviewed Wi-Fi, "
                           "Bluetooth and FM files separately.")
    if yt_dlp_staged:
        ytdlp_paragraph = (
            "The verified ARM `yt-dlp` is at `/data/podium/bin/yt-dlp`, so YouTube downloads\n"
            "work without a separate install. `ffmpeg` is not included; without it the tool\n"
            "saves YouTube's playable M4A stream but cannot re-encode or embed cover art.")
    else:
        ytdlp_paragraph = "The verified ARM `yt-dlp` is not included in this image."
    if podium_video_staged:
        video_paragraph = (
            "The video decoder helper is staged at `/data/podium/bin/podium-video`, so the\n"
            "Classic guest's Videos menu can play movies.")
    else:
        video_paragraph = "The video decoder helper is not included in this image."
    ssh_paragraph = (("SSH is on" if ssh_on else "SSH is off until you turn it on") +
                     ". On the Y2, open Settings > **Remote Access**: SSH over Wi-Fi and SSH over USB "
                     "each have a switch, and **Show Login** gives the address, user name and "
                     "password. You don't need a key. ")
    ssh_paragraph += ("It stays available over Wi-Fi while the iPod runs." if ssh_on or wifi_ssh_guest else
                      "Turn on **While iPod Runs** to keep it available over Wi-Fi in your iPod.")
    if owner_key_staged:
        ssh_paragraph += " This build also accepts the owner's key."
    if single:
        experience_sentence = (f"boots straight into {fw_name}. Press Menu and Select "
                               f"together for the Quick Menu; Advanced > Shut down iPod "
                               f"reaches the Iridium menu, which offers Restart "
                               f"{fw_name}, radio, networking, USB and SSH")
    else:
        experience_sentence = "starts the Iridium selector, where a system is chosen"
    guide = GUIDE.format(fw_name=fw_name, version=version, platform=platform, reborn_phrase=reborn_phrase,
                         experience=experience_sentence,
                         contents=contents, owner_key_sentence=owner_key_sentence,
                         classic_sentence=classic_sentence, first_start=first_start,
                         radio_before=radio_before, radio_paragraph=radio_paragraph,
                         ytdlp_paragraph=ytdlp_paragraph,
                         video_paragraph=video_paragraph, ssh_paragraph=ssh_paragraph)
    # The upstream release folder carries its own install.md, whose radio step
    # asks for a system.img copy. The Iridium image seeds that firmware itself,
    # so replace the user-facing guide instead of leaving two contradictory
    # instructions in the same folder.
    (out / "install.md").write_text(guide)
    (out / "VPOD-FLASH.md").write_text(guide)

    files = package_files(release, out)
    (out / "SHA256SUMS").write_text("".join(f"{sha256(p)}  {p.relative_to(out).as_posix()}\n" for p in files))
    z = None
    if not args.no_zip:
        z = out.parent / (name + ".zip")
        with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as zf:
            for p in [*files, out / "SHA256SUMS"]:
                if p.is_file():
                    zf.write(p, f"{name}/{p.relative_to(out).as_posix()}")
    # Never hand a package to a flasher just because its hashes agree: the
    # boot and recovery headers, payload boundaries, ramdisk and manifest must
    # all describe the bytes that are actually in the folder.
    try:
        boot_image_check.verify(release, out, z)
    except boot_image_check.CheckError as exc:
        raise SystemExit("boot-image verification failed:\n" + str(exc))
    out.rename(final_out)
    out = final_out
    if z:
        z.rename(final_zip)
        z = final_zip
    published = True
    shutil.rmtree(staging, ignore_errors=True)
    print(f"{out}: {n} vPod files in Y2ROOT.img ({stamp}), checks clean")
    if z:
        print(f"{z}: {z.stat().st_size / 1e6:.0f} MB")
    print("boot images: BOOTIMG and RECOVERY verified at the byte level")
    if args.update_key:
        # The same three images, signed for the update channel.
        upd = out.parent / name.replace("-first-flash", "-update")
        iridium_channel.package(out, versions, upd, args.update_key.expanduser(), args.update_notes)
        print(f"{upd}: signed over-the-air package ({iversion}, sequence {seq})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
