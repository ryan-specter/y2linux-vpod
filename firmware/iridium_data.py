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
                subprocess.run(["debugfs", "-R", f'dump "{path}" {dump}', str(image)], capture_output=True)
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


def without_packages(db: bytes, names) -> bytes:
    """An apk installed database (blank-line separated records) without the
    records of the named packages."""
    keep = [r for r in db.decode().split("\n\n")
            if not any(line == f"P:{n}" for line in r.splitlines() for n in names)]
    return "\n\n".join(keep).encode()


def desktop_entries(src: Path, tar: tarfile.TarFile) -> int:
    """Copy the desktop tar ("./desktop/...") into tar under iridium/,
    leaving out the SD card's programs (SD_PROGRAMS, /opt/apps)."""
    import io
    n = 0
    top = tarfile.TarInfo("iridium")
    top.type, top.mode = tarfile.DIRTYPE, 0o755
    tar.addfile(top)
    with tarfile.open(src) as t:
        for m in t:
            name = m.name[2:] if m.name.startswith("./") else m.name
            if not name.startswith("desktop"):
                continue
            inner = name[len("desktop/"):] if name.startswith("desktop/") else ""
            m.name = DESKTOP_PREFIX + name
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
    return n


def build(release_img: Path, desktop_tar: Path, out_img: Path) -> tuple[int, int]:
    """Write out_img; returns (release entries, desktop entries)."""
    p = image_params(release_img)
    with tempfile.TemporaryDirectory() as tmp:
        combined = Path(tmp) / "data.tar"
        with tarfile.open(combined, "w", format=tarfile.GNU_FORMAT) as tar:
            a = release_entries(release_img, tar)
            b = desktop_entries(desktop_tar, tar)
        out_img.unlink(missing_ok=True)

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
