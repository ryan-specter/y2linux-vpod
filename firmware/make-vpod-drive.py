#!/usr/bin/env python3
"""Build the vPod drive on a computer and write it to the player's microSD.

The vPod's hard drive is a partition of the microSD card that holds a whole
iPod disk: a partition table, the firmware partition (sector 63) and a FAT32
volume from sector 32768 to the end, as the vPod runtime and iTunes expect.
The player cannot make that FAT32 volume itself (its kernel has no loop
devices and its mkdosfs cannot write at an offset), so this script builds
the disk as a sparse file here, with Linux's mkfs.fat and mtools, and sends
only the parts that hold data (partition table, firmware, boot sectors,
FATs, folders and files: some tens of MB) to the partition over SSH.

    make-vpod-drive.py --sectors N --firmware firmware.bin --rockbox DIR \
        [--notes DIR] --ssh root@10.42.0.1 --key KEY --target /dev/mmcblk1p2

--sectors is the size of the target partition in 512-byte sectors. Without
--ssh the image is only built (--keep keeps it, for inspection).
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

FW_LBA = 63
PART_LBA = 32768            # 16 MB: the firmware partition fits before it
SECTOR = 512
CLUSTER_SECTORS = 64        # 32 KB clusters: FATs of about 12 MB per 100 GB


def run(*cmd, **kw):
    """Run a command, failing loudly."""
    return subprocess.run(cmd, check=True, **kw)


def build(image: Path, sectors: int, firmware: Path, rockbox: Path, notes) -> None:
    """Make the iPod disk in a sparse file of the given size."""
    with open(image, "wb") as f:
        f.truncate(sectors * SECTOR)
    table = (f"label: dos\nstart={FW_LBA}, size={PART_LBA - FW_LBA}, type=0\n"
             f"start={PART_LBA}, size={sectors - PART_LBA}, type=b\n")
    run("sfdisk", "-q", str(image), input=table.encode())
    with open(image, "r+b") as f:
        f.seek(FW_LBA * SECTOR)
        data = firmware.read_bytes()
        if FW_LBA * SECTOR + len(data) > PART_LBA * SECTOR:
            raise SystemExit("the firmware partition does not fit before sector 32768")
        f.write(data)
    run("mkfs.fat", "-F", "32", "-S", str(SECTOR), "-s", str(CLUSTER_SECTORS),
        "-h", str(PART_LBA), "--offset", str(PART_LBA), "-n", "IPOD",
        str(image), str((sectors - PART_LBA) // 2), stdout=subprocess.DEVNULL)
    vol = f"{image}@@{PART_LBA * SECTOR}"
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    for d in ("iPod_Control", "iPod_Control/iTunes", "iPod_Control/Music",
              "iPod_Control/Device", "Notes"):
        run("mmd", "-i", vol, "::/" + d, env=env)
    run("mcopy", "-s", "-i", vol, str(rockbox), "::/", env=env)
    if notes:
        for note in Path(notes).iterdir():
            run("mcopy", "-i", vol, str(note), "::/Notes/", env=env)
    add_bluetooth_notes(vol, env)


# The Bluetooth notes (see the runtime's note_hook.c): the menu and the
# action notes, at fixed sizes. Their text comes from Linux when the iPod
# reads them; what is on the disk is what a disk without the vPod shows.
NOTE_ACTIONS = ["Search", "On", "Off", "Here", "Wireless"] + [f"Device {n}" for n in range(1, 9)]


def add_bluetooth_notes(vol: str, env: dict) -> None:
    """Put Notes/Bluetooth.txt (4 KB) and Notes/.bt/*.txt (1 KB each) on the
    volume, padded with spaces."""
    def put(path: str, text: str, size: int) -> None:
        with tempfile.NamedTemporaryFile("wb", delete=False) as t:
            t.write(text.encode().ljust(size, b" "))
        try:
            run("mcopy", "-o", "-i", vol, t.name, "::/" + path, env=env)
        finally:
            os.unlink(t.name)
    put("Notes/Bluetooth.txt", "<title>Bluetooth</title>\nBluetooth needs the vPod.\n", 4096)
    run("mmd", "-i", vol, "::/Notes/.bt", env=env)
    for name in NOTE_ACTIONS:
        put(f"Notes/.bt/{name}.txt", "Press Menu to go back.\n", 1024)


def extents(image: Path):
    """The (offset, length) runs of the sparse file that hold data."""
    fd = os.open(image, os.O_RDONLY)
    try:
        end = os.fstat(fd).st_size
        off = 0
        while off < end:
            try:
                start = os.lseek(fd, off, os.SEEK_DATA)
            except OSError:
                break
            stop = os.lseek(fd, start, os.SEEK_HOLE)
            yield start, stop - start
            off = stop
    finally:
        os.close(fd)


def send(image: Path, ssh: list, target: str) -> None:
    """Write the data runs of the image to target on the player, at the same
    offsets, in 1 MB units (runs are aligned to 1 MB here)."""
    unit = 1 << 20
    runs = []
    for start, length in extents(image):
        a = start // unit * unit
        b = -(-(start + length) // unit) * unit
        if runs and a <= runs[-1][1]:
            runs[-1][1] = max(runs[-1][1], b)
        else:
            runs.append([a, b])
    total = sum(b - a for a, b in runs)
    print(f"sending {len(runs)} runs, {total >> 20} MB")
    with open(image, "rb") as f:
        for a, b in runs:
            f.seek(a)
            data = f.read(b - a)
            cmd = f"dd of={target} bs={unit} seek={a // unit} conv=notrunc 2>/dev/null"
            subprocess.run(ssh + [cmd], input=data, check=True)
    subprocess.run(ssh + ["sync"], check=True)


def main() -> int:
    """Build the drive, and write it when a player is given."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--sectors", type=int, required=True)
    ap.add_argument("--firmware", type=Path, required=True)
    ap.add_argument("--rockbox", type=Path, required=True, help="the .rockbox folder")
    ap.add_argument("--notes", type=Path)
    ap.add_argument("--ssh", help="user@host of the player")
    ap.add_argument("--key", default="~/.ssh/y2_ed25519")
    ap.add_argument("--target", default="/dev/mmcblk1p2")
    ap.add_argument("--keep", type=Path, help="keep the built image here")
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        image = args.keep or Path(tmp) / "drive.img"
        build(image, args.sectors, args.firmware, args.rockbox, args.notes)
        if args.ssh:
            ssh = ["ssh", "-i", os.path.expanduser(args.key), "-o", "BatchMode=yes", args.ssh]
            send(image, ssh, args.target)
    return 0


if __name__ == "__main__":
    sys.exit(main())
