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
iPod Video IPSW and the Rockbox zip) and contains software made from that
IPSW: it is for the owner's own player and is not for redistribution.

Usage:
    python3 firmware/make-flash-package.py \\
        --release .cache/Y2Linux-...-first-install-unpacked/Y2Linux-...-first-install \\
        --ipsw iPod_25.1.3.ipsw --rockbox rockbox-ipodvideo-4.0.zip --out DIR

Writes DIR/<release>-vpod/ (the folder to load in SP Flash Tool, with
flash-mtkclient.py and VPOD-FLASH.md) and DIR/<release>-vpod.zip (the same
folder, for Updater CE). Needs debugfs and e2fsck (e2fsprogs).
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
# The reviewed radio firmware extracted from the owner's stock image. It is
# kept outside git with the other large inputs; a package must carry it so a
# flashed player has Wi-Fi, Bluetooth and FM without a later system.img copy.
RADIO_CACHE = HERE / ".cache" / "radiofw"
# Homebrew installs e2fsprogs (debugfs, e2fsck) keg-only on macOS.
for _extra in ("/opt/homebrew/opt/e2fsprogs/sbin", "/usr/local/opt/e2fsprogs/sbin"):
    if os.path.isdir(_extra) and _extra not in os.environ.get("PATH", ""):
        os.environ["PATH"] = _extra + os.pathsep + os.environ.get("PATH", "")

# The partitions this package may write, and nothing else. A release whose
# scatter file downloads any other partition is refused.
ALLOWED = {"BOOTIMG", "RECOVERY", "ANDROID", "USRDATA"}

# Release files the package must contain.
IMAGES = {"BOOTIMG": "BOOTIMG.img", "RECOVERY": "RECOVERY.img",
          "ANDROID": "Y2ROOT.img", "USRDATA": "Y2DATA.img"}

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

    The input release defines the payload and documentation set; the two
    generated files are added explicitly.  Scanning ``output`` would also pick
    up a debug script, ``__pycache__`` or a read-back file and checksum it,
    leaving a ZIP whose checksum list names files it does not contain.
    """
    names = {p.relative_to(release) for p in release.rglob("*")
             if p.is_file() and output not in p.parents
             and "__pycache__" not in p.parts
             and p.suffix != ".pyc" and p.name not in {".DS_Store", "SHA256SUMS"}}
    names.update({Path("VPOD-FLASH.md"), Path("flash-mtkclient.py")})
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
    return starts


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


DESKTOP_RO_DIR = "opt/iridium/desktop-ro"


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


def inject(image: Path, stage: Path, stamp: str) -> int:
    """Put the staged vPod files into the system image. Returns the count."""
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
    # Copy via host temp file rather than debugfs "ln" because debugfs "rm" frees the inode.
    if (stage / "usr/libexec/reborn-splash").is_file() and exists("/usr/libexec/reborn-splash") and not exists("/usr/libexec/reborn-splash.y2linux"):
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
        sys.path.insert(0, str(HERE / "poc"))
        import patch_reborn_splash
        patched_splash.write_bytes(patch_reborn_splash.patch_bytes(orig_splash.read_bytes()))
        cmds += [f'rm "/usr/libexec/reborn-splash"',
                 f'write "{patched_splash}" "/usr/libexec/reborn-splash"',
                 'sif "/usr/libexec/reborn-splash" mode 0100755',
                 'sif "/usr/libexec/reborn-splash" uid 0',
                 'sif "/usr/libexec/reborn-splash" gid 0']

    # Ensure build-mode toggles from a previous Iridium image do not persist
    # across opposite flags (--no-owner-key vs --ssh-on / --keep-usb-network).
    stale_rms = [
        'rm "/usr/share/podium/owner_key.pub"',
        'rm "/usr/share/podium/ssh_on"',
        'rm "/usr/share/podium/seed/podium/flags/manual/ssh_no"',
        'rm "/usr/share/podium/seed/podium/usb-keep-network"',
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

    python3 flash-mtkclient.py /path/to/mtkclient [--keep-data] [--check-only]

Run it, then connect the switched-off Y2 by USB. It writes BOOTIMG,
RECOVERY, ANDROID (Y2ROOT.img) and, unless --keep-data, USRDATA (Y2DATA.img)
at their native EMMC_USER offsets, and nothing else.

Before anything is written, every target is read and must hold what that
partition holds: an Android boot image, or an ext4 file system with the same
volume label as the image going there. A wrong offset, or a player with a
different layout, stops it with nothing written. After each write, the
first 4 MB are read back and compared.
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

    for name, file, off, size, kind in rows:
        head = read(off, CHECK)
        if len(head) < CHECK:
            print(f"{name}: cannot read {hex(off)}: stopping, nothing written", flush=True)
            return 1
        if kind == "boot":
            ok = head[:8] == b"ANDROID!"
            what = "an Android boot image"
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
    print("done: unplug the Y2 and press Power", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
'''

GUIDE = """# Iridium for Innioasis Y2 (built on Y2Linux & Reborn): flashing

This folder is an Iridium release (built on Y2Linux {version} and including
Reborn, with credits in Settings -> About this player and on the boot splash)
whose system image carries the vPod compatibility layer (iPod software and
Rockbox), Gemini Voice/AI desktop tools, and modular self-repair (`iridium-repair`),
built {date} from your own IPSW and Rockbox zip. It is for your own player only.

What is written: BOOTIMG, RECOVERY, ANDROID (Y2ROOT.img) and USRDATA
(Y2DATA.img), the same partitions as the plain Y2Linux release. Preloader,
LK, the partition tables, NVRAM, calibration, PROTECT and SECCFG are never
written. Read the release's install.md first: the steps are the same.

## SP Flash Tool (Windows/Linux)

Download tab, **Download Only** (never Format All, Firmware Upgrade or Write
Memory). Load one of:

* `MT6582_preserve_data_scatter.txt`: BOOTIMG and ANDROID only. Keeps /data
  (settings, Wi-Fi, the radio firmware). Use this on a player that already
  runs Y2Linux.
* `MT6582_Android_scatter.txt`: the first install; also writes RECOVERY and
  a fresh USRDATA (erases /data).

Click Download, then connect the switched-off Y2.

## Innioasis Updater CE

Use the zip next to this folder the way you would use a Y2Linux release zip.

## mtkclient

First install (all four partitions, including a fresh USRDATA):

    python3 flash-mtkclient.py /path/to/mtkclient

Update an existing Y2Linux player (keeps /data):

    python3 flash-mtkclient.py /path/to/mtkclient --keep-data

(--keep-data skips USRDATA, like the preserve-data scatter; --check-only
reads and checks the targets without writing.) It works in one connection:
it reads each target first and stops, with nothing written, unless it holds
what that partition holds; every write is read back and compared.

## First start & updates

The Iridium boot splash crediting Y2Linux & Reborn gives way to the selector
(iPod / Rockbox / Desktop / Reborn). The first start copies vPod runtime
files to /data/podium and snapshots Iridium's modular overlay into
/data/iridium/overlay via `iridium-repair`. The packaged radio firmware is
verified and installed by `S90conduit` on that same start: Wi-Fi, Bluetooth
and FM work after the first boot, with no `system.img` to copy to the
player. If an upstream Y2Linux/Reborn OTA overwrites rootfs components while
retaining /data, `iridium-repair` restores Iridium's layer automatically
without deleting upstream Reborn tools or new trust keys.
"""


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
    ap.add_argument("--keep-usb-network", action="store_true",
                    help="development: keep the USB network (SSH) beside the drive in disk mode")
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
    args = ap.parse_args()
    if not args.seed_dir and (not args.ipsw or not args.rockbox):
        ap.error("pass either --seed-dir or both --ipsw and --rockbox")

    release = args.release.resolve()
    starts = check_release(release)
    manifest = json.loads((release / "manifest.json").read_text())
    version = manifest.get("release_version", "unknown")
    # Iridium-<version>-first-flash: handle both Y2Linux-*-first-install and
    # re-packaging an earlier Iridium-*-rN-first-flash input folder cleanly.
    name = re.sub(r"-r\d+-first-flash$", f"-r{args.iridium_revision}-first-flash", release.name)
    name = name.replace("Y2Linux-", "Iridium-").replace(
        "-first-install", f"-r{args.iridium_revision}-first-flash")
    if name == release.name:
        name += f"-r{args.iridium_revision}-first-flash"
    out = args.out.resolve() / name
    if out.exists():
        raise SystemExit(f"{out} exists: remove it first")

    inst = load_installer()
    missing = [str(src) for src, _, _ in inst.BUILT if not src.exists()]
    if missing:
        raise SystemExit("not built yet: " + ", ".join(missing))

    shutil.copytree(release, out)
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp) / "stage"
        if args.seed_dir:
            inst.stage_from_seed(stage, args.seed_dir)
        else:
            osos, firmware = inst.from_ipsw(args.ipsw)
            inst.put(stage, "data/podium/guest/osos.bin", osos, 0o644)
            inst.put(stage, "data/podium/guest/firmware.bin", firmware, 0o644)
            inst.put(stage, "data/podium/guest/identity",
                     f"{inst.detect_ipsw_identity(firmware)}\n".encode(), 0o644)
            inst.put(stage, "data/podium/rb/rockbox.bin", inst.from_rockbox(args.rockbox, stage), 0o644)
        inst.stage_rockbox_builds(stage, args.rockbox_build)
        for src, rel, mode in inst.staged_files():
            inst.put(stage, rel, src.read_bytes(), mode)
        pub_key = Path(__file__).resolve().parent / "iridium-release.pub"
        if pub_key.is_file():
            inst.put(stage, "usr/share/podium/iridium-release.pub", pub_key.read_bytes(), 0o644)
        if not args.no_owner_key:       # a public package carries nobody's key
            inst.stage_owner_key(stage, args.key)
        # SSH is off by default. The flag is a normal file on the card/disk, so
        # it can be removed over MTP or disk mode when a developer needs SSH.
        if args.ssh_on:
            inst.put(stage, "usr/share/podium/ssh_on", b"", 0o644)
        else:
            inst.put(stage, "data/podium/flags/manual/ssh_no", b"", 0o644)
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
            print("radiofw: SHA256SUMS verified")
        if args.keep_usb_network:
            inst.put(stage, "data/podium/usb-keep-network", b"", 0o644)
        if args.youtube_oauth:
            inst.put(stage, "data/podium/youtube-oauth.json",
                     args.youtube_oauth.read_bytes(), 0o600)
        if args.desktop_root:
            ro_files = stage_desktop_ro(stage, args.desktop_root.resolve())
            print(f"desktop system-image split: {ro_files} files in /{DESKTOP_RO_DIR}")
        h = hashlib.sha256()
        for p in sorted(stage.rglob("*")):
            if p.is_file():
                h.update(p.relative_to(stage).as_posix().encode() + p.read_bytes())
        stamp = f"vpod-{h.hexdigest()[:16]}"
        n = inject(out / "Y2ROOT.img", stage, stamp)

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
        iridium_channel.patch_boot(out / IMAGES[part], seq, sizes[part])
    print(f"update channel: {iversion}, sequence {seq}")

    r = subprocess.run(["e2fsck", "-fn", str(out / "Y2ROOT.img")], capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit("the system image does not check clean:\n" + r.stdout[-2000:])

    # The desktop goes into the data image, so it is there at the first boot.
    data_note = None
    if args.desktop_root:
        import iridium_data
        a, b = iridium_data.build(
            release / "Y2DATA.img", args.desktop_root.resolve(), out / "Y2DATA.img",
            iridium_data.DESKTOP_RO_PATHS)
        data_note = (f"{b} desktop entries at /data/iridium/desktop; "
                     f"/usr/share and libLLVM in the system image")
        print(f"Y2DATA.img: {a} release entries + {data_note}")

    # The repacked images differ in both digest and length from the release
    # manifest.  Update every record a flasher may read, including the
    # top-level recovery entry; a stale length truncates a boot image's
    # ramdisk and leaves the player at its splash.
    m = json.loads((out / "manifest.json").read_text())
    changed = [IMAGES[part] for part in ("ANDROID", "BOOTIMG", "RECOVERY")]
    if data_note:
        changed.append(IMAGES["USRDATA"])
    for filename in changed:
        sync_manifest_image(m, out, filename)
    m["vpod"] = {"stamp": stamp, "files": n, "built": datetime.date.today().isoformat(),
                 "note": "system image carries the vPod; for the owner's own player"}
    m["iridium"] = {"release_version": iversion, "update_sequence": seq,
                    "update_channel": iridium_channel.CHANNEL_URL}
    if data_note:
        m["iridium"]["desktop"] = data_note
    (out / "manifest.json").write_text(json.dumps(m, indent=2) + "\n")

    rows = []
    for part, f in IMAGES.items():
        kind = "boot" if part in ("BOOTIMG", "RECOVERY") else "ext4"
        size = (out / f).stat().st_size
        rows.append(f"{part} {f} {hex(starts[part])} {hex(size)} {kind}")
    (out / "flash-mtkclient.py").write_text(MTKCLIENT.replace("%ROWS%", "\n".join(rows)))
    (out / "VPOD-FLASH.md").write_text(GUIDE.format(version=version, date=datetime.date.today()))

    files = package_files(release, out)
    (out / "SHA256SUMS").write_text("".join(f"{sha256(p)}  {p.relative_to(out).as_posix()}\n" for p in files))
    print(f"{out}: {n} vPod files in Y2ROOT.img ({stamp}), checks clean")
    if not args.no_zip:
        z = out.parent / (name + ".zip")
        with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as zf:
            for p in [*files, out / "SHA256SUMS"]:
                if p.is_file():
                    zf.write(p, f"{name}/{p.relative_to(out).as_posix()}")
        print(f"{z}: {z.stat().st_size / 1e6:.0f} MB")
    if args.update_key:
        # The same three images, signed for the update channel.
        upd = out.parent / name.replace("-first-flash", "-update")
        iridium_channel.package(out, versions, upd, args.update_key.expanduser(), args.update_notes)
        print(f"{upd}: signed over-the-air package ({iversion}, sequence {seq})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
