#!/usr/bin/env python3
"""Install Rockbox theme zips into every Rockbox build on a Y2.

A Rockbox theme is a zip whose single top-level folder is ".rockbox": a
themes/<name>.cfg that names its skin files (wps/, sbs, fms), and the fonts,
backdrops and icons they use. On an iPod the owner unzips it over the drive's
.rockbox folder. On the Y2 each installed build has its own folder on the
internal storage (/data/podium/disk/.rockbox for the stock build,
.rockbox-<id> for a fork), and the guest's volume is generated from those
folders at guest start.

The internal storage is small (about 750 MB for everything), while a set of
themes is easily 100 MB and every build should get all of them. So the theme
files are stored once, on the microSD card's own FAT32 partition, under
STORE, and each build folder gets a symbolic link per theme file. The volume
builder follows links, so every guest sees ordinary files at the real paths
(.rockbox/wps/<theme>.wps and so on); nothing is copied three times.

Rules, chosen so a build's own files never change:
  * a theme file whose path does not exist in a build is linked in;
  * a path the build already has with identical bytes is left as it is;
  * a path the build already has with different bytes keeps the build's
    file, and is reported (a theme that ships its own copy of a stock font
    under the stock name, for example);
  * two zips that ship different bytes at the same path: the first zip on
    the command line wins, and the clash is reported.

Inputs: theme zips, and --host (an SSH target such as root@192.168.1.108).
Side effects: writes STORE on the player's card and links in each
/data/podium/disk/.rockbox* folder. The running guest does not see the
themes until it is started again (the volume is built at guest start); this
tool does not restart anything. --dry-run only extracts and reports.
It deliberately does not remove themes: deleting a link is an owner's
decision, and the store is shared by every build.

Zips are untrusted input: members with absolute paths, "..", backslashes or
characters FAT32 cannot store are refused, and nothing in a zip is executed.
"""
import argparse
import io
import os
import pathlib
import subprocess
import sys
import tarfile
import zipfile

# Where the theme files live on the player: the card's FAT32 partition, which
# has gigabytes free where the internal storage has megabytes.
STORE = "/media/sd/.iridium/rockbox-themes"
# The build folders the guest's volume is generated from.
BUILDS = "/data/podium/disk"
# Characters a FAT32 long name cannot hold; such a member could not be stored.
FAT_BAD = set('<>:"|?*') | {chr(c) for c in range(32)}
SSH_KEY = os.path.expanduser("~/.ssh/y2_ed25519")


def safe_member(name):
    """Return the member's path below .rockbox/ as a PurePosixPath, or None
    when the member must not be extracted (outside .rockbox, absolute, "..",
    a backslash or a character FAT32 cannot store). Directories return None
    too: folders are created from the files they hold. No side effects."""
    if name.endswith("/") or "\\" in name or name.startswith("/"):
        return None
    p = pathlib.PurePosixPath(name)
    if ".." in p.parts or not p.parts or p.parts[0] != ".rockbox" or len(p.parts) < 2:
        return None
    if any(ch in FAT_BAD for part in p.parts for ch in part):
        return None
    return p


def collect(zips):
    """Read every zip and return (files, report): files maps a path such as
    ".rockbox/wps/x.wps" to its bytes, the first zip winning a clash; report
    is a list of human-readable lines (refused members, clashes, a zip with
    no theme .cfg). Reads the zips only."""
    files, origin, report = {}, {}, []
    for z in zips:
        with zipfile.ZipFile(z) as zf:
            cfgs = 0
            for info in zf.infolist():
                p = safe_member(info.filename)
                if p is None:
                    if not info.filename.endswith("/"):
                        report.append(f"{z.name}: refused member {info.filename!r}")
                    continue
                data = zf.read(info)
                key = str(p)
                if p.parts[1] == "themes" and p.suffix == ".cfg":
                    cfgs += 1
                if key in files:
                    if files[key] != data:
                        report.append(f"{z.name}: {key} differs from {origin[key]}'s; kept {origin[key]}'s")
                    continue
                files[key], origin[key] = data, z.name
            if not cfgs:
                report.append(f"{z.name}: no .rockbox/themes/*.cfg - not a theme, nothing selectable")
    return files, report


def tar_of(files):
    """Return an uncompressed tar (bytes) holding files at their paths.
    No side effects."""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT) as tf:
        for key in sorted(files):
            info = tarfile.TarInfo(key)
            info.size = len(files[key])
            info.mode = 0o644
            tf.addfile(info, io.BytesIO(files[key]))
    return buf.getvalue()


# Runs on the player (busybox sh). For each stored file and each build folder:
# link it when the path is free, refresh a link that already points into the
# store, leave an identical file alone, and report a different one. Prints one
# summary line per build and a "kept" line per conflict.
LINK_SCRIPT = r'''
set -u
STORE="$1"; BUILDS="$2"
cd "$STORE" || exit 1
for b in "$BUILDS"/.rockbox*; do
    [ -d "$b" ] || continue
    linked=0; same=0; kept=0
    find .rockbox -type f > /tmp/rockbox-themes.list
    while IFS= read -r f; do
        rel=${f#.rockbox/}
        dst="$b/$rel"
        src="$STORE/$f"
        if [ -L "$dst" ]; then
            case "$(readlink "$dst")" in
            "$STORE"/*) ln -sfn "$src" "$dst"; linked=$((linked+1)); continue ;;
            esac
        fi
        if [ -e "$dst" ]; then
            if cmp -s "$src" "$dst"; then same=$((same+1))
            else kept=$((kept+1)); echo "kept ${b##*/}/$rel (the build's own file differs)"
            fi
            continue
        fi
        mkdir -p "${dst%/*}" && ln -s "$src" "$dst" && linked=$((linked+1))
    done < /tmp/rockbox-themes.list
    rm -f /tmp/rockbox-themes.list
    echo "${b##*/}: $linked linked, $same already identical, $kept kept"
done
'''


def ssh(host, remote, data):
    """Run `remote` (a command line) on the player with `data` (bytes) on its
    stdin; returns the CompletedProcess. LD_PRELOAD is dropped from the
    environment: a preloaded library in this desktop session breaks ssh."""
    env = {k: v for k, v in os.environ.items() if k != "LD_PRELOAD"}
    cmd = ["ssh", "-i", SSH_KEY, "-o", "BatchMode=yes", host, remote]
    return subprocess.run(cmd, input=data, env=env, capture_output=True)


def main():
    """Parse arguments, collect the zips, upload the store and link it into
    each build. Exit 0 on success, 1 when the player refused a step."""
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("zips", nargs="+", type=pathlib.Path)
    ap.add_argument("--host", default="root@192.168.1.229")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()
    files, report = collect(a.zips)
    size = sum(len(v) for v in files.values())
    print(f"{len(a.zips)} zip(s): {len(files)} files, {size // 1024} KiB")
    for line in report:
        print("  " + line)
    if a.dry_run:
        return 0
    # Upload: the tar goes to a temporary file first and is extracted only
    # once it arrived whole, so a dropped connection cannot leave a store
    # with half a file at a real path.
    upload = f'set -e; mkdir -p "{STORE}"; t="{STORE}/.upload.tar"; cat > "$t"; ' \
             f'tar -xf "$t" -C "{STORE}"; rm -f "$t"; sync; echo stored'
    r = ssh(a.host, upload, tar_of(files))
    sys.stdout.write(r.stdout.decode(errors="replace"))
    if r.returncode:
        sys.stderr.write(r.stderr.decode(errors="replace"))
        return 1
    r = ssh(a.host, f'sh -s -- "{STORE}" "{BUILDS}"', LINK_SCRIPT.encode())
    sys.stdout.write(r.stdout.decode(errors="replace"))
    if r.returncode:
        sys.stderr.write(r.stderr.decode(errors="replace"))
        return 1
    print("installed; the themes appear in each build's Theme menu after the guest's next start")
    return 0


if __name__ == "__main__":
    sys.exit(main())
