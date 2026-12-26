#!/usr/bin/env python3
"""Build a guest disk whose firmware partition satisfies the OS's own parse.

The firmware's resource volume (the one that carries `Resources/Fonts`) is
reached through two routines in the OS body, both decompiled 2026-12-10 from
the runtime image. This script writes the only disk layout they accept; the
layout is derived from their instructions, not from a guess, so each rule below
cites the address that enforces it.

**Finding the firmware partition** (`0x80a91b0`, `find_firmware_partition`):

    reads sector 0, requires the 0xAA55 signature at offset 0x1FE, then walks
    the four MBR entries in order and takes the FIRST whose type byte
    (0x1C2 + 16*i) is 0x00 or 0x3F. Its start LBA is the 32-bit value at
    0x1C6 + 16*i, its size the one at 0x1CA + 16*i.

    Two consequences drive this layout. An *unused* MBR slot also has type
    0x00 with start 0, so the firmware entry must occupy slot 0 or the scan
    locks onto an empty slot and reports the firmware partition as starting at
    sector 0. And the partition must not start at sector 0, because sector 0 is
    the MBR and the header checked below would be overwritten by it.

    When sector 0 holds "ER" instead the same routine parses an Apple Partition
    Map and matches the partition whose uppercased type name is APPLE_MDFW,
    which is the Mac-formatted path `podium-drive prepare-apm` already writes.

**Finding an image inside it** (`0x806ec1c`, `find_image`):

    reads ONE sector at the partition's start LBA and requires the word at
    offset 0x100 of it to be `]ih[` (0x5B68695D); anything else returns error
    32 before the directory is consulted at all. The word at 0x104 is the
    directory's byte offset relative to the partition start and must be a whole
    number of sectors. The directory is then read from

        partition_start + offset_at_0x104 / 512 + 1

    and holds up to 12 entries of 40 bytes:

        +0x00  device tag, `!ATA` or `NAND`
        +0x04  image type as a reversed four-character code (`crsr` = rsrc)
        +0x08  image id (halfword)
        +0x0C  image byte offset, relative to the partition start
        +0x10  image length in bytes
        +0x18  a size the caller takes >> 9

    The image's start LBA handed back is `partition_start + offset/512 + 1`,
    the same one-sector bias as the directory.

Because every offset in the header and the directory is relative to the
partition start, a genuine firmware image is self-consistent only when it is
written **verbatim, in full, at the partition start**. Relocating the resource
volume and rewriting the entries to point at it (what this script did before)
cannot work: the header at 0x100 is clobbered by the MBR when the partition
starts at sector 0, and the parse never reaches the entries.

**The unit: the guest's blocks are 4096 bytes, not 512.** `find_image` divides
the header's `0x104` by the block size the device reports through `vtable+0x2c`,
and every LBA the guest hands the ATA layer is that block number. Two
independent host runs pin the factor at 8:

- the stock disk's MBR entry 1 is type `0x3F`, start 63, size 16384, and the
  guest's one-block read lands at ATA LBA 131576 = (63 + 16384) x 8;
- an earlier rebuild of this script put entry 0 at start 0 with 163904 sectors,
  and the same read moved to ATA LBA 1311232 = 163904 x 8.

Each of those reads is **8 ATA sectors** — one 4096-byte block. The same factor
explains the media volume: its FAT32 boot sector sits at ATA LBA 187048, which
is block 23381. So the MBR's LBA and size fields must be written in 4096-byte
blocks, which is what this script does; writing them in 512-byte sectors (an
earlier version of this file) puts every partition eight times too far in.

Layout written (byte offsets are exact; ATA LBA = block x 8):

    block 0        MBR; slot 0 = the firmware partition (type 0x00), slot 1 =
                   the FAT32 data volume (type 0x0B); signature 0xAA55
    block 63       Firmware-38.9.0.5 verbatim, so its own `]ih[` at image
                   offset 0x100 lands at offset 0x100 of this block
    after it       one block holding a partition table whose one FAT32 entry
                   starts at its block 1. The OS opens its data volume at the
                   block after the firmware partition, probes it like a disk
                   (0xAA55 plus a table at 0x1BE, or "FAT" at 0x34), and its
                   USB presents the disk from that block on. This is the
                   player's layout (podium-drive classic-view); a bare volume
                   there restarted the guest after a host wrote its boot sector
    then           the FAT32 data volume, copied from classic-disk.img at ATA
                   LBA 187048 (or, with --minimal-data, a fresh volume that
                   also carries "FAT" at 0x34, as the player's volumes do)

Usage: python3 tools/make-firmware-disk.py OUT.img [--rvx DIR] [--games DIR]
                                         [--minimal-data]

`--rvx` copies RepriseOS extensions into the data volume's
`/Reprise/Extensions/`, the folder the guest reads at boot, so one image
carries the firmware and its extensions. The files are plain `.rvx`; mtools
(`mmd`, `mcopy`) writes them inside the FAT32 volume without mounting it.

`--games DIR` copies a game library into `iPod_Control/Games_RO/` and its
authorisation file `iPod_Control/iTunes/IC-Info.sidb` when the directory is a
backup of a real iPod volume (`DIR/iPod_Control/...`). It also accepts the
`Games_RO` folder itself. The authorisation file is bound to the donor iPod's
serial, so the guest must be given that same identity; this script copies data
only and never decrypts a game.

Verified against the image's own bytes (`od`, 2026-12-10): offset 0x100 is
`5b68695d` (`]ih[`) and 0x104 is `0x4000`, so with a 4096-byte block the
directory lands at image offset 0x5000, which is where it is. The `rsrc` entry
there reads devOffset 0x6000, length 0x5000000 and `+0x18` 0xE00; the parse's
`0x6000/4096 + 1` blocks plus `0xE00 >> 9` = 7 sectors of 512 resolves to image
offset 0x7E00, which holds the FAT16 `IPODRESOURC` boot sector whose own BPB
declares 163,840 sectors of 512 bytes = 0x5000000. Every field agrees, which is
why the image is copied verbatim rather than relocated.

The mistake this replaces: base 63 is a *block*, so the image belongs at disk
byte 63 * 4096 = ATA LBA 504. An earlier attempt wrote it at ATA LBA 63, eight
times too low, so `find_image` never had anything to read.

Not verified: no guest has been run against this layout. The check that would
prove it is, from firmware/.cache/classic:

    VPOD_SP=0x22020000 RUNNER --flat --bootinfo --disk OUT.img \
        --max-insns 300000000 --servicemap

and the pass condition is the registry global at 0x089d4f2c reporting a
non-empty list head (`VPOD_DUMP_MEM`) instead of `flag 1, head 0`, with the
disk trace showing a read at LBA 63 and then at the directory sector.
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SEC = 512  # the unit the ATA model serves, and the unit of every trace line
BLOCK = 4096  # the unit the guest's block layer uses; see the module docstring
PER_BLOCK = BLOCK // SEC  # 8

CACHE = "firmware/.cache/classic"

# The firmware partition starts where a real iPod's does, counted in the
# guest's own blocks. It must not be block 0: block 0 carries the MBR, and
# `find_image` needs the `]ih[` header at offset 0x100 of the partition's first
# block to survive.
FW_BLOCK = 63

# The data volume's FAT32 boot sector inside the stock image, and how much of
# it to carry over. 524,288 sectors of 512 bytes is 256 MiB, which is the
# volume the layer builds today.
SRC_DATA_LBA = 187048
DATA_SEC = 524288
# A freshly formatted volume uses the guest's 4096-byte sectors, one per
# cluster. FAT32 needs at least 65,525 clusters, and a host that types the
# volume by cluster count (mtools, macOS) reads a 256 MiB one as FAT16 and
# refuses it, so the formatted volume is 512 MiB (131,072 clusters).
MINIMAL_DATA_SEC = 2 * DATA_SEC

MBR_TYPE_FIRMWARE = 0x00  # accepted by the scan at 0x80a9244, alongside 0x3F
MBR_TYPE_FAT32_LBA = 0x0B
IMAGE_MAGIC = 0x5B68695D  # ']ih[', compared at 0x806ec88


def mbr_entry(boot, typ, start_block, block_count):
    """Return one 16-byte MBR entry, with its addresses in guest blocks.

    Only the fields the firmware reads are filled: the type byte at +4 and the
    32-bit start and count at +8 and +12, both counted in 4096-byte blocks
    because that is the unit the guest multiplies by 8 to reach the ATA layer.
    The CHS fields stay zero; the scan at 0x80a9240 never looks at them.
    """
    entry = bytearray(16)
    entry[0] = 0x80 if boot else 0x00
    entry[4] = typ
    struct.pack_into("<I", entry, 8, start_block)
    struct.pack_into("<I", entry, 12, block_count)
    return entry


def _pure_python_fat32(sectors):
    """Build a minimal valid 4096-byte-sector FAT32 volume without mkfs.fat."""
    total_bytes = sectors * SEC
    total_blocks = total_bytes // BLOCK
    rsvd_sec = 32
    num_fats = 2
    # Each FAT32 entry is 4 bytes -> 1024 entries per 4096-byte sector.
    fat_sz = ((total_blocks - rsvd_sec) + 1023) // 1024
    # Recompute exact clusters for FSInfo free count
    data_sec = total_blocks - rsvd_sec - num_fats * fat_sz
    free_clusters = max(0, data_sec - 1)

    vol = bytearray(total_bytes)

    # Boot sector (sector 0)
    vol[0:3] = b"\xeb\x58\x90"
    vol[3:11] = b"MSDOS5.0"
    struct.pack_into("<H", vol, 11, BLOCK)          # BPB_BytsPerSec = 4096
    vol[13] = 1                                     # BPB_SecPerClus = 1
    struct.pack_into("<H", vol, 14, rsvd_sec)       # BPB_RsvdSecCnt = 32
    vol[16] = num_fats                              # BPB_NumFATs = 2
    struct.pack_into("<H", vol, 17, 0)              # BPB_RootEntCnt = 0
    struct.pack_into("<H", vol, 19, 0)              # BPB_TotSec16 = 0
    vol[21] = 0xF8                                  # BPB_Media
    struct.pack_into("<H", vol, 22, 0)              # BPB_FATSz16 = 0
    struct.pack_into("<H", vol, 24, 63)             # BPB_SecPerTrk
    struct.pack_into("<H", vol, 26, 255)            # BPB_NumHeads
    struct.pack_into("<I", vol, 28, 0)              # BPB_HiddSec
    struct.pack_into("<I", vol, 32, total_blocks)   # BPB_TotSec32
    struct.pack_into("<I", vol, 36, fat_sz)         # BPB_FATSz32
    struct.pack_into("<H", vol, 40, 0)              # BPB_ExtFlags
    struct.pack_into("<H", vol, 42, 0)              # BPB_FSVer
    struct.pack_into("<I", vol, 44, 2)              # BPB_RootClus = 2
    struct.pack_into("<H", vol, 48, 1)              # BPB_FSInfo = 1
    struct.pack_into("<H", vol, 50, 6)              # BPB_BkBootSec = 6
    vol[64] = 0x80                                  # BS_DrvNum
    vol[66] = 0x29                                  # BS_BootSig
    struct.pack_into("<I", vol, 67, 0x1D0D0D0C)     # BS_VolID
    vol[71:82] = b"IPOD       "                     # BS_VolLab
    vol[82:90] = b"FAT32   "                        # BS_FilSysType
    vol[510:512] = b"\x55\xaa"

    # FSInfo (sector 1)
    fsi = BLOCK
    struct.pack_into("<I", vol, fsi + 0, 0x41615252)
    struct.pack_into("<I", vol, fsi + 484, 0x61417272)
    struct.pack_into("<I", vol, fsi + 488, free_clusters)
    struct.pack_into("<I", vol, fsi + 492, 3)
    vol[fsi + 510:fsi + 512] = b"\x55\xaa"

    # Backup boot sector (sector 6) & backup FSInfo (sector 7)
    vol[6 * BLOCK:7 * BLOCK] = vol[0:BLOCK]
    vol[7 * BLOCK:8 * BLOCK] = vol[BLOCK:2 * BLOCK]

    # FAT1 & FAT2 initial entries: [0]=media, [1]=EOC, [2]=root dir EOC
    for f in range(num_fats):
        foff = (rsvd_sec + f * fat_sz) * BLOCK
        struct.pack_into("<III", vol, foff, 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)

    return bytes(vol)


def minimal_volume(sectors):
    """Return a freshly formatted FAT32 volume of `sectors` 512-byte sectors
    with no files.

    The UI gate needs a valid data volume, not a particular one. Formatting it
    here removes the stock disk image from that gate's inputs. The volume id is
    fixed, so two builds produce the same bytes; falls back to a pure-Python
    4096-byte-sector FAT32 formatter when `mkfs.fat` is absent.
    """
    if not shutil.which("mkfs.fat"):
        return mark_volume(_pure_python_fat32(sectors))
    with tempfile.TemporaryDirectory(prefix="classic-vol-") as directory:
        path = Path(directory) / "volume.img"
        # -C makes the file; the size is in 1024-byte blocks. -i fixes the
        # volume serial so the image is reproducible. -S BLOCK: the partition
        # table counts 4096-byte blocks, so the guest's USB disk reports
        # 4096-byte logical blocks, and a host refuses a FAT whose sector is
        # smaller than that (Linux: "logical sector size too small for
        # device"). The Y2's own formatter writes the same 4096-byte sectors.
        subprocess.run(
            ["mkfs.fat", "-F", "32", "-S", str(BLOCK), "-i", "1D0D0D0C",
             "-n", "IPOD", "-C", str(path), str(sectors * SEC // 1024)],
            check=True, capture_output=True)
        volume = path.read_bytes()
    if len(volume) != sectors * SEC:
        raise SystemExit(
            f"mkfs.fat produced {len(volume)} bytes, expected {sectors * SEC}")
    return mark_volume(volume)


def mark_volume(volume):
    """Return the FAT32 volume with the iPod OS's volume mark written in.

    The Classic OS opens its data volume at the block right after the firmware
    partition and probes that block like a disk: it needs 0xAA55 and either a
    partition table at 0x1BE or the bytes "FAT" at 0x34 (measured on the player
    2026-12-12; see tools/classic-real-view). mkfs.fat writes neither, and the
    OS then never mounts the volume: no music, no settings, no RepriseOS
    extensions (rig trace 2026-12-22: one read of the volume, no FAT read).
    0x34 is in the 12 bytes FAT32 reserves; computers ignore it. The mark goes
    into the boot sector and its backup (BPB_BkBootSec logical sectors later),
    the same two places `podium-drive mark` writes on the player.
    """
    out = bytearray(volume)
    if out[0x52:0x5A] != b"FAT32   " or out[510:512] != b"\x55\xaa":
        raise SystemExit("mark_volume: not a FAT32 boot sector")
    sector_bytes = struct.unpack_from("<H", out, 11)[0]
    backup = struct.unpack_from("<H", out, 50)[0] * sector_bytes
    for base in (0, backup):
        out[base + 0x34:base + 0x37] = b"FAT"
    return bytes(out)


def install_rvx(image, offset, directory):
    """Copy every .rvx of `directory` into /Reprise/Extensions of the FAT32
    volume whose first byte is `offset`. Returns the number written.

    mtools addresses a filesystem inside a file as `image@@offset`, so the
    volume needs no loop mount and no root. A missing mtools is reported by
    the caller's image check, not hidden.
    """
    files = sorted(Path(directory).glob("*.rvx"))
    if not files:
        return 0
    if not shutil.which("mmd") or not shutil.which("mcopy"):
        print("[!] mtools (mmd/mcopy) not installed; skipping .rvx copy into FAT32 volume",
              file=sys.stderr)
        return 0
    base = f"{image}@@{offset}"
    # The folders may already exist from an earlier run; mmd's failure is the
    # only signal of that, and it is not an error here.
    subprocess.run(["mmd", "-i", base, "::/Reprise", "::/Reprise/Extensions"],
                   capture_output=True)
    for path in files:
        subprocess.run(["mcopy", "-o", "-i", base, str(path), "::/Reprise/Extensions/"],
                       check=True, capture_output=True)
        # One line per file: the build log then shows each extension landing in
        # the image, and its size is what the guest will read from that folder.
        # stderr: stdout is the builder's structured report, which a caller
        # parses; the human log must not enter it.
        print(f"  extension           {path.name} ({path.stat().st_size} bytes)"
              " -> /Reprise/Extensions/", file=sys.stderr)
    return len(files)


def find_games(directory):
    """Return (bundles, licence_file) for a supplied game library.

    A backup of a real iPod volume has `iPod_Control/Games_RO` and
    `iPod_Control/iTunes/IC-Info.sidb`; a bare library has the `Games_RO`
    folder. The licence file is optional because an unencrypted or locally
    built game does not need one. Refuses an empty library before the image is
    allocated, so a wrong path cannot leave a disk with no games.
    """
    root = Path(directory)
    if not root.is_dir():
        raise SystemExit(f"--games {directory} is not a directory")
    if (root / "iPod_Control" / "Games_RO").is_dir():
        volume = root
        games = root / "iPod_Control" / "Games_RO"
    elif (root / "Games_RO").is_dir():
        volume = root
        games = root / "Games_RO"
    else:
        volume = root
        games = root
    bundles = sorted(p for p in games.iterdir()
                     if p.is_dir() and not p.name.startswith(".")
                     and (p / "Manifest.plist").is_file())
    if not bundles:
        raise SystemExit(
            f"--games {directory} holds no game bundle (no child directory "
            "with a Manifest.plist); refusing to build a disk with an empty "
            "Games_RO folder"
        )
    licence = volume / "iPod_Control" / "iTunes" / "IC-Info.sidb"
    return bundles, (licence if licence.is_file() else None)


def install_games(image, offset, bundles, licence):
    """Copy the game bundles and the donor's auth file into the built volume.

    A bundle is a directory whose root holds `Manifest.plist`, the file the
    firmware scans for. `IC-Info.sidb` is copied beside them because the
    guest's own FairPlay path reads it at launch; the file is not opened or
    altered here. Returns (bundles_copied, licence_copied).
    """
    base = f"{image}@@{offset}"
    subprocess.run(["mmd", "-i", base, "::/iPod_Control",
                    "::/iPod_Control/Games_RO", "::/iPod_Control/iTunes"],
                   capture_output=True)
    for bundle in bundles:
        subprocess.run(["mcopy", "-s", "-o", "-i", base, str(bundle),
                        "::/iPod_Control/Games_RO/"],
                       check=True, capture_output=True)
    if licence is not None:
        subprocess.run(["mcopy", "-o", "-i", base, str(licence),
                        "::/iPod_Control/iTunes/IC-Info.sidb"],
                       check=True, capture_output=True)
    return len(bundles), licence is not None


def main(out_path, rvx_dir=None, games_dir=None, minimal_data=False):
    # Validate the game source before the 364 MB image is allocated, so a
    # wrong path fails at once and leaves no half-written disk behind.
    game_bundles = game_licence = None
    if games_dir is not None:
        game_bundles, game_licence = find_games(games_dir)
    try:
        with open(f"{CACHE}/qemu/Firmware-38.9.0.5", "rb") as handle:
            firmware = handle.read()
    except FileNotFoundError:
        # Apple's partition image is not in git; the fetch tool is the way in.
        raise SystemExit(
            f"missing {CACHE}/qemu/Firmware-38.9.0.5; run "
            "tools/fetch-classic-firmware --url (release asset) or --from "
            "(local Firmware-38.9.0.5 or 2.0.5 IPSW)"
        )
    # A stock volume carries a library; the UI only needs a mountable FAT32
    # volume, and the language screen is drawn before any library lookup.
    if minimal_data:
        stock = None
    else:
        try:
            stock = Path(f"{CACHE}/classic-disk.img").read_bytes()
        except FileNotFoundError:
            raise SystemExit(
                f"missing {CACHE}/classic-disk.img; pass --minimal-data to build "
                "a fresh empty data volume instead of the stock one"
            )

    # Refuse to build a disk the parse cannot accept, rather than emit one that
    # fails 300 M instructions later for a reason nobody can see.
    header_magic = struct.unpack_from("<I", firmware, 0x100)[0]
    if header_magic != IMAGE_MAGIC:
        raise SystemExit(
            f"{CACHE}/qemu/Firmware-38.9.0.5 has 0x{header_magic:08x} at "
            f"offset 0x100, not the ]ih[ magic 0x{IMAGE_MAGIC:08x}; this image "
            "is not a firmware partition image and the guest would reject it"
        )
    directory_offset = struct.unpack_from("<I", firmware, 0x104)[0]
    if directory_offset % BLOCK:
        raise SystemExit(
            f"the image's directory offset 0x{directory_offset:x} is not a "
            f"whole number of {BLOCK}-byte blocks; find_image divides it by "
            "the device's block size at 0x806eca0 and rejects a remainder"
        )
    if FW_BLOCK == 0:
        raise SystemExit("the firmware partition must not start at block 0")

    fw_blocks = (len(firmware) + BLOCK - 1) // BLOCK
    # The block after the firmware partition is where the OS opens its data
    # volume and the first block its USB presents to a computer, so it holds a
    # one-entry partition table, as on the player (podium-drive classic-view):
    # a bare volume there restarted the guest after every USB session whose
    # host wrote the boot sector (docs/evidence/2026-12-21-usb-restart-layout).
    table_block = FW_BLOCK + fw_blocks
    data_block = table_block + 1
    data_sec = MINIMAL_DATA_SEC if minimal_data else DATA_SEC
    total_sectors = (data_block + data_sec // PER_BLOCK) * PER_BLOCK
    out = bytearray(total_sectors * SEC)

    # The firmware image goes down verbatim: every offset in its header and in
    # its directory entries is relative to this block, so editing or relocating
    # any part of it breaks the parse that reads them.
    fw_byte = FW_BLOCK * BLOCK
    out[fw_byte:fw_byte + len(firmware)] = firmware

    data_byte = data_block * BLOCK
    if minimal_data:
        out[data_byte:data_byte + data_sec * SEC] = minimal_volume(data_sec)
    else:
        out[data_byte:data_byte + DATA_SEC * SEC] = \
            stock[SRC_DATA_LBA * SEC:(SRC_DATA_LBA + DATA_SEC) * SEC]

    # Slot 0 carries the firmware partition so the first-match scan cannot lock
    # onto an empty slot, whose zero type byte reads as type 0x00 start 0.
    mbr = bytearray(SEC)
    mbr[446:462] = mbr_entry(True, MBR_TYPE_FIRMWARE, FW_BLOCK, fw_blocks)
    mbr[462:478] = mbr_entry(
        False, MBR_TYPE_FAT32_LBA, data_block, data_sec // PER_BLOCK
    )
    mbr[510:512] = b"\x55\xaa"
    out[0:SEC] = mbr

    # The presented disk's own table: the volume at its block 1, in the
    # 4096-byte blocks the guest presents.
    table = bytearray(SEC)
    table[446:462] = mbr_entry(False, MBR_TYPE_FAT32_LBA, 1, data_sec // PER_BLOCK)
    table[510:512] = b"\x55\xaa"
    out[table_block * BLOCK:table_block * BLOCK + SEC] = table

    with open(out_path, "wb") as handle:
        handle.write(bytes(out))

    directory_block = FW_BLOCK + directory_offset // BLOCK + 1
    written = install_rvx(out_path, data_byte, rvx_dir) if rvx_dir else 0
    games = licence = 0
    if games_dir:
        games, licence = install_games(out_path, data_byte, game_bundles, game_licence)
    print(json.dumps({"data_offset": data_byte, "data_block": data_block,
                      "extensions": written, "games": games,
                      "licence": bool(licence)})
          if os.environ.get("CLASSIC_DISK_JSON") else "")
    print(
        f"{out_path}: {total_sectors} sectors of {SEC} bytes\n"
        f"  firmware partition  block {FW_BLOCK} (ATA LBA "
        f"{FW_BLOCK * PER_BLOCK}), {fw_blocks} blocks; ]ih[ at byte "
        f"0x{fw_byte + 0x100:x}\n"
        f"  image directory     block {directory_block} (ATA LBA "
        f"{directory_block * PER_BLOCK}); header 0x104 = "
        f"0x{directory_offset:x}, image offset 0x{directory_offset + BLOCK:x}\n"
        f"  presented table     block {table_block} (ATA LBA "
        f"{table_block * PER_BLOCK}), volume at its block 1\n"
        f"  data volume         block {data_block} (ATA LBA "
        f"{data_block * PER_BLOCK}), {data_sec // PER_BLOCK} blocks"
        + (f"\n  extensions          {written} .rvx in /Reprise/Extensions" if rvx_dir else "")
        + (f"\n  games               {games} bundle(s) in /iPod_Control/Games_RO"
           + (" with IC-Info.sidb" if licence else "")
           if games_dir else "")
    )


DEFAULT_RVX = (Path(__file__).resolve().parent.parent
               / "firmware" / "guest" / "classic-2.0.5" / "extensions")

if __name__ == "__main__":
    args = sys.argv[1:]
    # Every built disk carries the tracked extension set unless the caller
    # names another one, so a fresh build boots RepriseOS with its extensions.
    rvx = DEFAULT_RVX if DEFAULT_RVX.is_dir() else None
    if "--rvx" in args:
        i = args.index("--rvx")
        rvx = args[i + 1]
        del args[i:i + 2]
    elif "--no-rvx" in args:
        args.remove("--no-rvx")
        rvx = None
    games = None
    if "--games" in args:
        i = args.index("--games")
        if i + 1 >= len(args):
            raise SystemExit("--games needs a directory")
        games = args[i + 1]
        del args[i:i + 2]
    minimal = "--minimal-data" in args
    if minimal:
        args.remove("--minimal-data")
    main(args[0] if args else "/tmp/disk-e.img", rvx, games, minimal)
