#!/usr/bin/env python3
"""Host test for tools/usb-host-matrix's on-disk contract.

Why: a host-format test is only useful if the checker refuses a map that has
lost the firmware, moved the data volume over it, or changed the filesystem.
This builds the two layouts by hand (no mkfs, no Mac, no player) and asserts
both the passing and the dangerous cases.  The real host runs are separate:
`tools/usb-host-matrix linux-format` and `mac-remote`.
"""
import importlib.machinery
import importlib.util
import math
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TOOL = ROOT / "tools" / "usb-host-matrix"


def load_tool():
    """Load the extensionless tool as a module."""
    loader = importlib.machinery.SourceFileLoader("usb_host_matrix", str(TOOL))
    spec = importlib.util.spec_from_loader("usb_host_matrix", loader)
    mod = importlib.util.module_from_spec(spec)
    loader.exec_module(mod)
    return mod


def write_mbr_image(path: Path, mutate=None) -> None:
    """A small Windows-style disk: firmware at 63, FAT32 at 32768."""
    total = 65536
    with open(path, "wb") as f:
        f.truncate(total * 512)
    m = bytearray(512)
    m[446 + 4] = 0
    m[446 + 8:446 + 12] = struct.pack("<I", 63)
    m[446 + 12:446 + 16] = struct.pack("<I", 32768 - 63)
    m[462 + 4] = 0x0B
    m[462 + 8:462 + 12] = struct.pack("<I", 32768)
    m[462 + 12:462 + 16] = struct.pack("<I", total - 32768)
    m[510:512] = b"\x55\xaa"
    if mutate == "overlap":
        m[462 + 8:462 + 12] = struct.pack("<I", 100)
    with open(path, "r+b") as f:
        f.seek(0)
        f.write(m)
        f.seek(63 * 512)
        f.write(b"firmware-bytes" + bytes(512 - 14))
        f.seek(32768 * 512)
        boot = bytearray(512)
        boot[71:75] = b"IPOD"
        boot[82:90] = b"FAT32   "
        boot[510:512] = b"\x55\xaa"
        f.write(boot)


def write_apm_image(path: Path, mutate=None) -> None:
    """A small Mac-style disk: APM, Apple_MDFW at 63, HFS+ at 262208."""
    total = 393216
    hfs = 262208
    count = 512
    with open(path, "wb") as f:
        f.truncate(total * 512)
        b0 = bytearray(512)
        b0[0:2] = b"ER"
        b0[2:4] = struct.pack(">H", 512)
        b0[4:8] = struct.pack(">I", total)
        f.seek(0)
        f.write(b0)

        def entry(i, start, n, kind, name):
            e = bytearray(512)
            e[0:2] = b"PM"
            e[4:8] = struct.pack(">I", 3)
            e[8:12] = struct.pack(">I", start)
            e[12:16] = struct.pack(">I", n)
            e[16:16 + len(name)] = name.encode()
            e[48:48 + len(kind)] = kind.encode()
            e[84:88] = struct.pack(">I", n)
            f.seek(i * 512)
            f.write(e)

        entry(1, 1, 63, "Apple_partition_map", "Apple")
        entry(2, 63, 65536, "Apple_MDFW", "firmware")
        entry(3, hfs, count, "Apple_HFS", "IPOD")
        f.seek(63 * 512)
        f.write(b"firmware-bytes" + bytes(512 - 14))
        f.seek(hfs * 512 + 1024)
        f.write(b"H+")
        f.seek(hfs * 512 + 1024 + 40)
        f.write(struct.pack(">II", 4096, 64))  # 256 KiB, inside 512 sectors


def main() -> int:
    """Run the positive and negative checks; exit 1 on any failure."""
    tool = load_tool()
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        fw = tmp / "fw.bin"
        fw.write_bytes(b"firmware-bytes")

        win = tmp / "win.img"
        write_mbr_image(win)
        info = tool.check(win, "windows", fw)
        assert info["ok"], info
        assert info["firmware_start"] == 63
        assert info["volume_start"] == 32768
        assert info["volume_type"] == "vfat"

        apm = tmp / "mac.img"
        write_apm_image(apm)
        info = tool.check(apm, "mac", fw)
        assert info["ok"], info
        assert info["firmware_start"] == 63
        assert info["volume_start"] == 262208
        assert info["hfs_header"] == "H+"

        # A different firmware or a moved volume must not pass.
        bad = tmp / "bad.img"
        write_mbr_image(bad)
        bad.write_bytes(bad.read_bytes().replace(b"firmware-bytes", b"other-bytes", 1))
        assert not tool.check(bad, "windows", fw)["ok"]

        overlap = tmp / "overlap.img"
        write_mbr_image(overlap, mutate="overlap")
        assert not tool.check(overlap, "windows", fw)["ok"]

        # The Mac checker must not accept the Windows map, and vice versa.
        assert not tool.check(win, "mac", fw)["ok"]
        assert not tool.check(apm, "windows", fw)["ok"]

        print("test-host-matrix: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
