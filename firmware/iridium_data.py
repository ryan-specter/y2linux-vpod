#!/usr/bin/env python3
"""Build Iridium's data image: the release's /data plus the Iridium desktop.

The player's /data partition (USRDATA, ext4, 800 MiB) is flashed from the
release's Y2DATA.img. Iridium's desktop is its own small Linux (an Alpine
armv7 root, ~340 MB, run in a chroot by iridium-desktop) and lives at
/data/iridium/desktop, on the internal storage for speed. This module makes a
new Y2DATA.img that holds both, so the desktop works at the first boot with
nothing to unpack.

How: every entry of the release image is read with debugfs (mode, owner,
contents, symbolic links) and written to one tar together with the desktop's
tar (taken from a working player with numeric owners); `mke2fs -d` then makes
the ext4 image from that tar with the release image's label and UUID, and
`e2fsck -fn` checks it. The desktop's files are owned by root except the
desktop account's home, whatever owner the source tar recorded for them.

    python3 firmware/iridium_data.py RELEASE/Y2DATA.img desktop-root.tar OUT.img

Needs e2fsprogs 1.47.1 or newer (mke2fs -d with a tar file) and debugfs.
"""
from __future__ import annotations

import io
import os
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path

DESKTOP_HOME = "home/"           # entries below this keep their owners
DESKTOP_PREFIX = "iridium/"      # where the desktop's "./desktop" goes in /data
EXTRA_INODES = 120000            # the desktop has ~11k entries; leave room for growth
# Files that belong to the desktop root but are also carried in the source
# overlay, so a desktop-root tar made before the file existed still produces a
# complete image.  The overlay is the source tree used here; the live copy on
# a player is only an installed copy.
OVERLAY_DIR = Path(__file__).with_name("poc") / "desktop-overlay"
# Desktop files the overlay owns.  They are injected after the source tar so a
# desktop-root tar made before a launcher or panel change cannot undo it.  The
# overlay is a source tree; a player's installed copy is never read here.
OVERLAY_FILES = {
    "usr/bin/xdg-open": 0o755,
    "usr/bin/apk": 0o755,
    "etc/sudoers.d/iridium-apk": 0o440,
    "usr/bin/iridium-appmenu": 0o755,
    # Rofi and the XCB/XKB payloads its Alpine package depends on.  Some
    # working-player tars have the package records but not these files; the
    # overlay keeps a rebuilt image from losing the application launcher.
    "usr/bin/rofi": 0o755,
    "usr/lib/libxkbcommon-x11.so.0": 0o755,
    "usr/lib/libxcb-cursor.so.0": 0o755,
    "usr/lib/libxcb-ewmh.so.2": 0o755,
    "usr/lib/libxcb-icccm.so.4": 0o755,
    "usr/lib/libxcb-image.so.0": 0o755,
    "usr/lib/libxcb-render-util.so.0": 0o755,
    "usr/bin/iridium-ctl": 0o755,
    "usr/bin/iridium-y2-settings": 0o755,
    "usr/bin/iridium-youtube-desktop": 0o755,
    "usr/bin/iridium-tray": 0o755,
    "usr/share/applications/iridium-apps.desktop": 0o644,
    "usr/share/applications/iridium-calculator.desktop": 0o644,
    "usr/share/applications/iridium-editor.desktop": 0o644,
    "usr/share/applications/iridium-settings.desktop": 0o644,
    "usr/share/applications/iridium-y2-settings.desktop": 0o644,
    "usr/share/applications/iridium-youtube.desktop": 0o644,
    "usr/share/applications/brasero.desktop": 0o644,
    "usr/share/applications/libfm-pref-apps.desktop": 0o644,
    "usr/share/applications/lxsession-default-apps.desktop": 0o644,
    "usr/share/applications/lxsession-edit.desktop": 0o644,
    "usr/share/applications/lxshortcut.desktop": 0o644,
    "usr/share/applications/openbox.desktop": 0o644,
    "usr/share/applications/org.gnome.Rhythmbox3.device.desktop": 0o644,
    "usr/share/applications/pcmanfm-desktop-pref.desktop": 0o644,
    "usr/share/applications/tint2.desktop": 0o644,
    "usr/share/applications/tint2conf.desktop": 0o644,
    "usr/share/applications/x11vnc.desktop": 0o644,
    "etc/skel/Desktop/youtube.desktop": 0o644,
    "etc/skel/Desktop/y2-settings.desktop": 0o644,
    "etc/xdg/rofi/iridium.rasi": 0o644,
    "etc/xdg/tint2/iridium.tint2rc": 0o644,
    "etc/xdg/openbox/menu.xml": 0o644,
}

# Bloat paths pruned from source desktop-root tars during image assembly.
STRIP_PREFIXES = (
    "usr/bin/brasero",
    "usr/lib/brasero3/",
    "usr/share/brasero/",
    "usr/lib/libbrasero-",
    "usr/lib/girepository-1.0/Brasero",
    "usr/lib/rhythmbox/plugins/cd-recorder/",
    "usr/share/applications/brasero.desktop",
    "usr/share/applications/iridium-gemini.desktop",
    "etc/skel/Desktop/gemini.desktop",
    "home/iridium/Desktop/gemini.desktop",
    "usr/bin/iridium-ai",
    "usr/local/bin/freebuff",
    "usr/bin/gemini",
    "opt/apps/npm-global/bin/gemini",
)


def debugfs(image: Path, request: str) -> str:
    """Run one read-only debugfs request and return its output."""
    r = subprocess.run(["debugfs", "-R", request, str(image)], capture_output=True, text=True)
    return r.stdout


def image_params(image: Path) -> dict:
    """The label, UUID, block size and block count of an ext4 image."""
    out = subprocess.run(["dumpe2fs", "-h", str(image)], capture_output=True, text=True).stdout
    def field(name: str) -> str:
        m = re.search(rf"^{re.escape(name)}:\s*(.*)$", out, re.M)
        return m.group(1).strip() if m else ""
    return {"label": field("Filesystem volume name"), "uuid": field("Filesystem UUID"),
            "block_size": int(field("Block size") or 4096), "blocks": int(field("Block count") or 0)}


# One line of debugfs "ls -l": inode, mode (octal), (links), uid, gid, size, date, name.
LS_LINE = re.compile(r"^\s*(\d+)\s+(\d+)\s+\(\d+\)\s+(\d+)\s+(\d+)\s+(\d+)\s+\S+\s+\S+\s+(.*)$")


def walk(image: Path, path: str = "/"):
    """Yield (path, mode, uid, gid) for every entry below path, parents first."""
    for line in debugfs(image, f'ls -l "{path}"').splitlines():
        m = LS_LINE.match(line)
        if not m:
            continue
        _, mode, uid, gid, _, name = m.groups()
        if name in (".", ".."):
            continue
        child = path.rstrip("/") + "/" + name
        mode_i = int(mode, 8)
        yield child, mode_i, int(uid), int(gid)
        if mode_i & 0o170000 == 0o040000 and name != "lost+found":
            yield from walk(image, child)


def release_entries(image: Path, tar: tarfile.TarFile) -> int:
    """Copy every entry of the release image into tar; returns the count."""
    n = 0
    with tempfile.TemporaryDirectory() as tmp:
        for path, mode, uid, gid in walk(image):
            if path == "/lost+found":
                continue
            info = tarfile.TarInfo(path.lstrip("/"))
            info.mode, info.uid, info.gid = mode & 0o7777, uid, gid
            info.mtime = int(time.time())
            kind = mode & 0o170000
            if kind == 0o040000:
                info.type = tarfile.DIRTYPE
                tar.addfile(info)
            elif kind == 0o120000:
                info.type = tarfile.SYMTYPE
                info.linkname = debugfs(image, f'stat "{path}"').split('Fast link dest: "')[-1].split('"')[0]
                tar.addfile(info)
            elif kind == 0o100000:
                dump = Path(tmp) / "f"
                r = subprocess.run(["debugfs", "-R", f'dump "{path}" "{dump}"', str(image)],
                                   capture_output=True, text=True)
                if not dump.is_file():
                    raise SystemExit(f"debugfs could not read {path}: {r.stdout}{r.stderr}")
                data = dump.read_bytes()
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
            else:
                continue                    # no devices or pipes in a data image
            n += 1
    return n


# Programs that live on the SD card's apps volume (iridium-desktop's
# /opt/apps, bound over /usr/lib/<dir>), not in the desktop root: their files
# are left out of the image (the folders stay, empty, as mount points) and
# their package records too, so a new player's package manager does not
# believe them installed. Iridium > Tools > Install Firefox puts them back.
SD_PROGRAMS = {"firefox-esr": "usr/lib/firefox-esr/"}

# The desktop's immutable bulk.  A first-flash has a 512 MB system image
# (Y2ROOT, about 230 MB free) and an 800 MB data image (Y2DATA); keeping these
# two paths in Y2ROOT and mounting them into the desktop at session start
# leaves enough room for the release and the writable rest of the desktop in
# Y2DATA.  The paths are writable through the bind mount so apk can still
# update files here.
DESKTOP_RO_PATHS = ("usr/share/", "usr/lib/libLLVM.so.22.1")


def without_packages(db: bytes, names) -> bytes:
    """An apk installed database (blank-line separated records) without the
    records of the named packages."""
    keep = [r for r in db.decode().split("\n\n")
            if not any(line == f"P:{n}" for line in r.splitlines() for n in names)]
    return "\n\n".join(keep).encode()


def desktop_entries(src: Path, tar: tarfile.TarFile, exclude=()) -> int:
    """Copy the desktop tar ("./desktop/...") into tar under iridium/,
    leaving out the SD card's programs (SD_PROGRAMS, /opt/apps) and every
    path in exclude.

    An excluded directory is added as an empty directory because the desktop
    launcher mounts the real one over it.  The files in OVERLAY_FILES are
    always written last and the source tar's copies are discarded.  They are
    the system launchers, panel and menu, and a working-player tar can contain
    an older or hand-edited copy; the overlay, not that copy, must win a
    rebuild.  Parent directories of overlay files are forced to 0755 so a
    working-player tar's private mode cannot hide the theme from the desktop
    user.
    """
    exclude = tuple(exclude)
    overlay_names = {DESKTOP_PREFIX + "desktop/" + rel for rel in OVERLAY_FILES}
    overlay_dirs: set[str] = set()
    for rel in OVERLAY_FILES:
        parts = (DESKTOP_PREFIX + "desktop/" + rel).split("/")[:-1]
        for i in range(1, len(parts) + 1):
            overlay_dirs.add("/".join(parts[:i]))
    for rel in OVERLAY_FILES:
        if not (OVERLAY_DIR / rel).is_file():
            # Check before reading the source tar: a missing overlay must fail
            # the build even when the source tar happens to contain the file.
            raise SystemExit(f"desktop overlay is missing {OVERLAY_DIR / rel}")

    n = 0
    dirs = {"iridium"}
    top = tarfile.TarInfo("iridium")
    top.type, top.mode = tarfile.DIRTYPE, 0o755
    tar.addfile(top)

    def add_dir(name: str) -> None:
        """Add a missing parent directory before an overlay file is written."""
        if name in dirs:
            return
        parent = name.rsplit("/", 1)[0]
        if parent:
            add_dir(parent)
        info = tarfile.TarInfo(name)
        info.type, info.mode = tarfile.DIRTYPE, 0o755
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        info.mtime = int(time.time())
        tar.addfile(info)
        dirs.add(name)

    with tarfile.open(src) as t:
        for m in t:
            name = m.name[2:] if m.name.startswith("./") else m.name
            if not name.startswith("desktop"):
                continue
            inner = name[len("desktop/"):] if name.startswith("desktop/") else ""
            m.name = DESKTOP_PREFIX + name
            # The source tar may list a file before its directory, or omit an
            # intermediate directory.  mke2fs -d needs each parent present.
            parent = m.name.rsplit("/", 1)[0]
            if parent:
                add_dir(parent)
            if m.isdir():
                if m.name in overlay_dirs:
                    m.mode = 0o755
                dirs.add(m.name)
            if m.name in overlay_names:
                continue                    # the overlays below are authoritative
            if any(inner == p.rstrip("/") or inner.startswith(p) for p in STRIP_PREFIXES):
                continue                    # pruned bloat/retired entries
            if any(inner == p.rstrip("/") or inner.startswith(p) for p in exclude):
                if m.isdir():
                    # The directory was registered above without an entry.
                    # Remove it from the seen set so add_dir writes the empty
                    # bind-mount target into the image.
                    dirs.discard(m.name)
                    add_dir(m.name)
                continue
            if not inner.startswith(DESKTOP_HOME):
                m.uid = m.gid = 0           # system files belong to root
            m.uname = m.gname = ""
            skip = ("opt/apps/",) + tuple(SD_PROGRAMS.values())
            if any(inner.startswith(d) for d in skip):
                continue                    # on the SD card, not in the image
            if m.isreg() and inner in ("lib/apk/db/installed", "etc/apk/world"):
                data = t.extractfile(m).read()
                if inner.endswith("installed"):
                    data = without_packages(data, SD_PROGRAMS)
                else:
                    data = b"".join(l + b"\n" for l in data.splitlines() if l.decode() not in SD_PROGRAMS)
                m.size = len(data)
                tar.addfile(m, io.BytesIO(data))
            elif m.isreg():
                tar.addfile(m, t.extractfile(m))
            else:
                tar.addfile(m)
            n += 1

    # The overlay is deliberately narrow: system launchers, the panel and the
    # menu, not user files.  They must be root-owned in the image and carry
    # their real executable bits.  Adding them after the source loop makes the
    # result independent of whether the working-player tar is old, new, or
    # carries a modified copy.
    for rel, mode in OVERLAY_FILES.items():
        add_dir((DESKTOP_PREFIX + "desktop/" + rel).rsplit("/", 1)[0])
        info = tarfile.TarInfo(DESKTOP_PREFIX + "desktop/" + rel)
        info.mode = mode
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        info.mtime = int(time.time())
        data = (OVERLAY_DIR / rel).read_bytes()
        info.size = len(data)
        tar.addfile(info, io.BytesIO(data))
        n += 1
    return n


def build(release_img: Path, desktop_tar: Path, out_img: Path, exclude=()) -> tuple[int, int]:
    """Write out_img; returns (release entries, desktop entries).

    exclude names desktop paths kept in the system image instead; they are
    omitted here and their directories are left as empty mount points.
    A payload larger than the release's file system is reported before
    mke2fs is called, because mke2fs aborts with an opaque buffer-overflow
    message when the tar does not fit.
    """
    p = image_params(release_img)
    with tempfile.TemporaryDirectory() as tmp:
        combined = Path(tmp) / "data.tar"
        with tarfile.open(combined, "w", format=tarfile.GNU_FORMAT) as tar:
            a = release_entries(release_img, tar)
            b = desktop_entries(desktop_tar, tar, exclude)
        out_img.unlink(missing_ok=True)
        capacity = p["blocks"] * p["block_size"]
        if combined.stat().st_size > capacity:
            raise SystemExit(
                f"the data payload is {combined.stat().st_size} bytes, larger than "
                f"the {capacity}-byte release image; move a desktop path to the "
                f"system image or prune it")

        def run_mke2fs(src_path: Path) -> subprocess.CompletedProcess:
            cmd = ["mke2fs", "-q", "-F", "-t", "ext4", "-b", str(p["block_size"]), "-I", "256",
                   "-N", str(EXTRA_INODES), "-L", p["label"], "-U", p["uuid"], "-d", str(src_path),
                   str(out_img), str(p["blocks"])]
            return subprocess.run(cmd, capture_output=True, text=True)

        r = run_mke2fs(combined)
        if r.returncode != 0 and ("without-libarchive" in r.stderr or "Not a directory" in r.stderr):
            # Older e2fsprogs (< 1.47.1) or builds without libarchive only
            # accept a directory for -d. When running as root (e.g. inside
            # Docker), extract with preserved uid/gid/modes/symlinks and retry.
            if os.geteuid() != 0:
                raise SystemExit("mke2fs cannot read tarballs directly here; run packaging inside Docker as root")
            root_dir = Path(tmp) / "root"
            root_dir.mkdir(parents=True, exist_ok=True)
            subprocess.run(["tar", "-xpf", str(combined), "-C", str(root_dir), "--numeric-owner"],
                           check=True)
            out_img.unlink(missing_ok=True)
            r = run_mke2fs(root_dir)
        if r.returncode != 0:
            raise SystemExit("mke2fs failed: " + r.stderr)
    r = subprocess.run(["e2fsck", "-fn", str(out_img)], capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit("the data image does not check clean:\n" + r.stdout[-2000:])
    return a, b


def main() -> int:
    """Command line: RELEASE_Y2DATA DESKTOP_TAR OUT."""
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    a, b = build(Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]))
    print(f"{sys.argv[3]}: {a} release entries, {b} desktop entries, checks clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
