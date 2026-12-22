#!/usr/bin/env python3
"""Split the verified Y2 readback into a current-state flash package.

The raw readback is a native EMMC_USER image: the kernel-visible logical disk
starts at native byte 0xB80000, so the partition table's linear address maps
to native EMMC as linear - 0x880000 (physical_start_addr + 0xB80000). This tool
reads the PMT from the raw image tail, checks the live SSH layout evidence
against the raw bytes at those native offsets, and writes:

- all split partition images (flashable ones in the package root, protected
  ones under metadata/not-for-flash/)
- primary and preserve-data scatter files for SP Flash Tool / Updater CE
- a standalone MTKClient script using native EMMC_USER offsets
- manifest.json, metadata, README-style install.md and SHA256SUMS

Safety: this tool never opens a device and never marks a protected partition
downloadable. The package is prepared, not permission to flash.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import json
import re
import shutil
import struct
import sys
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_TEMPLATE = (
    REPO_ROOT
    / "docs/evidence/2026-12-17-readback-flash-package"
    / "MT6582_Android_scatter.template.txt"
)
FLASH_SCRIPT_SOURCE = Path(__file__).resolve().parent / "flash-readback-package.py"
DEFAULT_VERSION = "1.0.0-beta.9.3.53"

NATIVE_USER_SIZE = 0x1D2000000        # 7,818,182,656 bytes: raw readback / physical EMMC_USER
LOGICAL_USER_SIZE = 0x1CFF80000       # 7,784,103,936 bytes: /dev/mmcblk0 exported disk
NATIVE_USER_PREFIX = 0xB80000         # logical disk starts here in native EMMC_USER
LEGACY_USER_BASE = 0x1400000          # scatter linear_start_addr = physical_start_addr + this
DA_NON_USER_PREFIX = LEGACY_USER_BASE - NATIVE_USER_PREFIX  # 0x880000
RAW_LOGICAL_TAIL_SIZE = 0x1500000     # native tail after FAT; holds PMT page
BOOT_PARTITION_SIZE = 0x400000        # 4 MiB per EMMC boot hardware partition
PMT_PAGE_SIZE = 0x100000              # PMT page at raw size - 1 MiB
PMT_ENTRY_SIZE = 88
PMT_MAX_ENTRIES = 40
PMT_MAGIC = b"1vTP1.0\x00"

EXPECTED_PMT_ORDER = [
    "PRELOADER", "MBR", "EBR1", "PRO_INFO", "NVRAM", "PROTECT_F",
    "PROTECT_S", "SECCFG", "UBOOT", "BOOTIMG", "RECOVERY", "SEC_RO",
    "MISC", "LOGO", "EBR2", "EXPDB", "ANDROID", "CACHE", "USRDATA",
    "FAT", "BMTPOOL",
]

PROTECTED_REASONS = {
    "PRELOADER": "EMMC_BOOT_1 preloader",
    "MBR": "master boot record and partition table",
    "EBR1": "extended boot record 1 and partition table",
    "PRO_INFO": "device/product information",
    "NVRAM": "calibration and per-device identity data",
    "PROTECT_F": "protected device data",
    "PROTECT_S": "protected device data",
    "SECCFG": "security configuration",
    "UBOOT": "LK bootloader",
    "SEC_RO": "security/radio configuration",
    "EBR2": "extended boot record 2 and partition table",
    "BMTPOOL": "vendor reserved sentinel region",
}

PRIMARY_DOWNLOAD = [
    "BOOTIMG", "RECOVERY", "MISC", "LOGO", "EXPDB", "ANDROID", "CACHE",
    "USRDATA", "FAT",
]
PRESERVE_DOWNLOAD = ["BOOTIMG", "ANDROID"]
IMAGE_NAMES = {"ANDROID": "Y2ROOT.img", "USRDATA": "Y2DATA.img"}
CHECK_KINDS = {
    "BOOTIMG": "boot",
    "RECOVERY": "boot",
    "ANDROID": "ext4",
    "CACHE": "ext4",
    "USRDATA": "ext4",
    "MISC": "raw",
    "LOGO": "raw",
    "EXPDB": "raw",
    "FAT": "raw",
}
NOT_FOR_FLASH = "metadata/not-for-flash"

LIVE_PARTITIONS = {
    "mmcblk0p1": {"partition": "EBR1", "size_bytes": 1024,
                  "note": "kernel exports only 2 sectors of EBR1's 0x80000 window"},
    "mmcblk0p2": {"partition": "PROTECT_F"},
    "mmcblk0p3": {"partition": "PROTECT_S"},
    "mmcblk0p4": {"partition": "SEC_RO"},
    "mmcblk0p5": {"partition": "ANDROID"},
    "mmcblk0p6": {"partition": "CACHE"},
    "mmcblk0p7": {"partition": "USRDATA"},
    "mmcblk0p8": {"partition": "FAT"},
}


@dataclass(frozen=True)
class PmtEntry:
    index: int
    name: str
    size: int
    linear: int


@dataclass
class ScatterDoc:
    preamble: list[bytes]
    blocks: list[list[bytes]]

    def fields(self, block: int) -> dict[str, str]:
        result = {}
        for line in self.blocks[block]:
            match = re.match(rb"^  ([a-z_]+):\s*(.*?)\s*$", line)
            if match:
                result[match.group(1).decode("ascii")] = match.group(2).decode("ascii")
        return result


def fail(message: str) -> None:
    raise SystemExit(f"error: {message}")


def sha256_file(path: Path) -> str:
    """Hash one file in 8 MiB chunks."""
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        while True:
            block = handle.read(8 << 20)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()


def copy_range_with_hash(
    src: Path, offset: int, length: int, dst: Path, chunk_size: int = 8 << 20
) -> str:
    """Copy a byte range to dst and return the SHA-256 of the copied bytes."""
    dst.parent.mkdir(parents=True, exist_ok=True)
    digest = hashlib.sha256()
    remaining = length
    with src.open("rb") as source, dst.open("wb") as target:
        source.seek(offset)
        while remaining:
            block = source.read(min(chunk_size, remaining))
            if not block:
                fail(f"short read from {src} at offset {hex(offset)}")
            target.write(block)
            digest.update(block)
            remaining -= len(block)
    if dst.stat().st_size != length:
        fail(f"{dst} has {dst.stat().st_size} bytes, expected {length}")
    return digest.hexdigest()


def raw_slice(raw: Path, offset: int, length: int) -> bytes:
    with raw.open("rb") as handle:
        handle.seek(offset)
        data = handle.read(length)
    if len(data) != length:
        fail(f"short read from {raw} at {hex(offset)}")
    return data


def parse_pmt(raw: Path) -> tuple[list[PmtEntry], int]:
    """Read and validate the PMT page at raw size - 1 MiB."""
    size = raw.stat().st_size
    if size != NATIVE_USER_SIZE:
        fail(f"{raw} is {size} bytes, expected native user size {NATIVE_USER_SIZE}")
    pmt_offset = size - PMT_PAGE_SIZE
    with raw.open("rb") as handle:
        handle.seek(pmt_offset)
        page = handle.read(0x2000)
    if len(page) < 0x1000:
        fail("short PMT page read")
    if not page.startswith(PMT_MAGIC):
        fail(f"bad PMT header at {hex(pmt_offset)}: {page[:16]!r}")
    if page[0x1000:0x1008] != b"1TPM1.0\x00":
        fail(f"unexpected PMT backup header at {hex(pmt_offset + 0x1000)}: "
             f"{page[0x1000:0x1008]!r}")
    entries = []
    for index in range(PMT_MAX_ENTRIES):
        start = 8 + index * PMT_ENTRY_SIZE
        record = page[start:start + PMT_ENTRY_SIZE]
        if len(record) < PMT_ENTRY_SIZE:
            break
        raw_name = record[:32].split(b"\0", 1)[0]
        if not raw_name:
            if any(record):
                fail(f"PMT entry {index} has no name but is not empty")
            break
        try:
            name = raw_name.decode("ascii")
        except UnicodeDecodeError:
            fail(f"PMT entry {index} has a non-ASCII name")
        values = struct.unpack("<7Q", record[32:88])
        entries.append(PmtEntry(index, name, values[4], values[5]))
    names = [entry.name for entry in entries]
    if names != EXPECTED_PMT_ORDER:
        fail(f"PMT names differ from the expected Y2 21-partition layout: {names}")
    return entries, pmt_offset


def build_parts(entries: list[PmtEntry]) -> dict[str, dict]:
    """Compute all three address spaces and download flags for each PMT row."""
    parts = {}
    selected_primary = set(PRIMARY_DOWNLOAD)
    selected_preserve = set(PRESERVE_DOWNLOAD)
    if selected_preserve - selected_primary:
        fail("preserve-data set must be a subset of the primary set")
    if selected_primary & set(PROTECTED_REASONS):
        fail("protected partition is in the primary download set")

    for entry in entries:
        name = entry.name
        protected = name in PROTECTED_REASONS
        if protected and (name in selected_primary or name in selected_preserve):
            fail(f"protected partition {name} is selected for download")
        if name == "PRELOADER":
            region = "EMMC_BOOT_1"
            linear = entry.linear
            physical = entry.linear
            native = None
        elif name == "BMTPOOL":
            region = "EMMC_USER"
            linear = entry.linear
            physical = entry.linear
            native = None
        else:
            region = "EMMC_USER"
            linear = entry.linear
            physical = linear - LEGACY_USER_BASE
            native = physical + NATIVE_USER_PREFIX
            if physical < 0 or physical + entry.size > LOGICAL_USER_SIZE:
                fail(f"{name} outside logical disk: physical {hex(physical)} size {hex(entry.size)}")
            if native != linear - DA_NON_USER_PREFIX:
                fail(f"{name} address-space inconsistency")
        if name == "BMTPOOL":
            if entry.linear != 0xFFFF00A8 or entry.size != 0x1500000:
                fail("unexpected BMTPOOL sentinel")
        file_name = None
        if name not in ("BMTPOOL",):
            if name == "PRELOADER":
                file_name = f"{NOT_FOR_FLASH}/PRELOADER.bin"
            elif protected:
                file_name = f"{NOT_FOR_FLASH}/{name}.img"
            elif name in selected_primary:
                file_name = IMAGE_NAMES.get(name, f"{name}.img")
            else:
                fail(f"unclassified partition {name}")
        part = {
            "name": name,
            "file": file_name,
            "region": region,
            "partition_size_bytes": entry.size,
            "linear_start_bytes": linear,
            "physical_start_bytes": physical,
            "native_user_start_bytes": native,
            "download_primary": name in selected_primary,
            "download_preserve": name in selected_preserve,
            "protected": protected,
            "protected_reason": PROTECTED_REASONS.get(name),
            "check_kind": CHECK_KINDS.get(name) if name in selected_primary else None,
            "live_node": None,
            "sha256": None,
            "image_size_bytes": None,
            "size_bytes": None,
        }
        if name == "PRELOADER":
            part["pmt_vendor_span_bytes"] = entry.size
            part["note"] = "EMMC_BOOT_1 readback is 4 MiB; PMT span is a vendor span"
        parts[name] = part
    return parts


def ext4_label_at(raw: Path, offset: int):
    """Return ext4 label from raw at partition offset + 1024, or None."""
    with raw.open("rb") as handle:
        handle.seek(offset + 1024)
        sb = handle.read(1024)
    if len(sb) < 1024 or sb[0x38:0x3A] != b"\x53\xef":
        return None
    return sb[0x78:0x88].rstrip(b"\0")


def verify_live(live_path: Path, raw: Path, parts: dict[str, dict]) -> dict:
    """Cross-check the SSH sysfs layout and static sample hashes against the raw readback."""
    live = json.loads(live_path.read_text(encoding="utf-8"))
    disk = live["disk"]
    if disk.get("path") != "/dev/mmcblk0":
        fail(f"unexpected live disk path: {disk.get('path')}")
    if disk.get("size_bytes") != LOGICAL_USER_SIZE or disk.get("size_sectors", 0) * 512 != LOGICAL_USER_SIZE:
        fail(f"live mmcblk0 size differs from {hex(LOGICAL_USER_SIZE)}")

    user_parts = [p for p in parts.values()
                  if p["region"] == "EMMC_USER" and p["name"] != "BMTPOOL"]
    user_sorted = sorted(user_parts, key=lambda p: p["physical_start_bytes"])
    position = 0
    for part in user_sorted:
        if part["physical_start_bytes"] != position:
            fail(f"PMT gap/overlap before {part['name']}")
        position += part["partition_size_bytes"]
    if position != LOGICAL_USER_SIZE:
        fail(f"PMT user end {hex(position)} != logical disk size {hex(LOGICAL_USER_SIZE)}")

    raw_size = raw.stat().st_size
    if raw_size != NATIVE_USER_PREFIX + LOGICAL_USER_SIZE + RAW_LOGICAL_TAIL_SIZE:
        fail("raw size/tail arithmetic differs from expected layout")

    live_parts = {Path(item["node"]).name: item for item in live["partitions"]}
    if set(live_parts) != set(LIVE_PARTITIONS):
        fail(f"live partition nodes differ from expected p1..p8: {sorted(live_parts)}")
    for node, expected in LIVE_PARTITIONS.items():
        item = live_parts[node]
        part = parts[expected["partition"]]
        part["live_node"] = f"/dev/mmcblk0p{node[-1]}"
        if item["start_sector"] * 512 != item["start_bytes"]:
            fail(f"live {node} start sector/byte mismatch")
        if item["start_bytes"] != part["physical_start_bytes"]:
            fail(f"live {node} start {hex(item['start_bytes'])} != "
                 f"{part['name']} physical start {hex(part['physical_start_bytes'])}")
        expected_size = expected.get("size_bytes", part["partition_size_bytes"])
        if item["size_sectors"] * 512 != item["size_bytes"]:
            fail(f"live {node} size sector/byte mismatch")
        if item["size_bytes"] != expected_size:
            fail(f"live {node} size {hex(item['size_bytes'])} != expected {hex(expected_size)}")
        if "note" in expected:
            part["live_note"] = expected["note"]

    samples = live.get("samples", {})
    static_checks = [
        ("mbr_sector0_sha256", "MBR", 512, "sha256"),
        ("ebr1_sector0_sha256", "EBR1", 512, "sha256"),
        ("ebr2_sector0_sha256", "EBR2", 512, "sha256"),
        ("fat_vbr_96_sha256", "FAT", 96, "sha256"),
        ("sec_ro_head16_hex", "SEC_RO", 16, "hex"),
    ]
    for key, name, length, mode in static_checks:
        if key not in samples:
            fail(f"live layout missing sample {key}")
        offset = parts[name]["native_user_start_bytes"]
        data = raw_slice(raw, offset, length)
        actual = hashlib.sha256(data).hexdigest() if mode == "sha256" else data.hex()
        if actual != samples[key]:
            fail(f"{name} raw bytes at native {hex(offset)} do not match live {key}")
        if length >= 512 and data[510:512] != b"\x55\xaa":
            fail(f"{name} missing 0x55AA end signature")
    for name in ("ANDROID", "USRDATA", "CACHE", "PROTECT_F", "PROTECT_S"):
        label = ext4_label_at(raw, parts[name]["native_user_start_bytes"])
        if label is None:
            fail(f"{name} has no ext4 superblock at its native offset")
        if name in ("ANDROID", "USRDATA"):
            expected_label = b"Y2ROOT" if name == "ANDROID" else b"Y2DATA"
            if label != expected_label:
                fail(f"{name} ext4 label {label!r} != {expected_label!r}")
    if raw_slice(raw, parts["BOOTIMG"]["native_user_start_bytes"], 8) != b"ANDROID!":
        fail("BOOTIMG does not start with ANDROID!")
    if raw_slice(raw, parts["RECOVERY"]["native_user_start_bytes"], 8) != b"ANDROID!":
        fail("RECOVERY does not start with ANDROID!")
    return live


def parse_scatter(text: str) -> ScatterDoc:
    """Split a scatter file into preamble and per-row line blocks."""
    preamble: list[bytes] = []
    blocks: list[list[bytes]] = []
    current: list[bytes] | None = None
    for line in text.encode("utf-8").splitlines(keepends=True):
        if line.startswith(b"- partition_index:"):
            current = [line]
            blocks.append(current)
        elif current is None:
            preamble.append(line)
        else:
            current.append(line)
    return ScatterDoc(preamble, blocks)


def block_name(doc: ScatterDoc, index: int) -> str:
    return doc.fields(index)["partition_name"]


def validate_template(template: ScatterDoc, entries: list[PmtEntry], parts: dict[str, dict]) -> None:
    """Ensure the template is the exact 21-row layout this tool expects."""
    names = [block_name(template, i) for i in range(len(template.blocks))]
    if names != [entry.name for entry in entries]:
        fail(f"template partition order differs from PMT: {names}")
    for i, name in enumerate(names):
        fields = template.fields(i)
        part = parts[name]
        if int(fields["linear_start_addr"], 0) != part["linear_start_bytes"]:
            fail(f"template linear start mismatch for {name}")
        if int(fields["physical_start_addr"], 0) != part["physical_start_bytes"]:
            fail(f"template physical start mismatch for {name}")
        if fields["region"] != part["region"]:
            fail(f"template region mismatch for {name}")
        size = int(fields["partition_size"], 0)
        if name == "FAT":
            if size not in (0, part["partition_size_bytes"]):
                fail(f"unexpected template FAT size {hex(size)}")
        elif size != part["partition_size_bytes"]:
            fail(f"template size mismatch for {name}")
    if "MBR" not in names or "EBR1" not in names:
        fail("template lacks MBR/EBR1 rows needed by legacy scatter detection")


def set_scatter_field(doc: ScatterDoc, block_index: int, key: str, value: str) -> None:
    prefix = f"  {key}:".encode("ascii")
    for i, line in enumerate(doc.blocks[block_index]):
        if line.startswith(prefix):
            ending = b"\n" if line.endswith(b"\n") else b""
            doc.blocks[block_index][i] = prefix + b" " + value.encode("ascii") + ending
            return
    fail(f"scatter block {block_index} has no field {key}")


def render_scatter(
    template: ScatterDoc, parts: dict[str, dict], selected_names: list[str]
) -> str:
    """Write a 21-row scatter with the chosen rows downloadable and all others NONE."""
    doc = copy.deepcopy(template)
    selected = set(selected_names)
    if selected & set(PROTECTED_REASONS):
        fail("refusing protected partition in scatter selection")
    for i in range(len(doc.blocks)):
        fields = doc.fields(i)
        name = fields["partition_name"]
        part = parts[name]
        set_scatter_field(doc, i, "linear_start_addr", f"0x{part['linear_start_bytes']:x}")
        set_scatter_field(doc, i, "physical_start_addr", f"0x{part['physical_start_bytes']:x}")
        set_scatter_field(doc, i, "partition_size", f"0x{part['partition_size_bytes']:x}")
        if name in selected:
            if not part["file"] or part["protected"]:
                fail(f"partition {name} has no downloadable image")
            set_scatter_field(doc, i, "file_name", part["file"])
            set_scatter_field(doc, i, "is_download", "true")
            if fields["type"].strip().upper() == "NONE":
                set_scatter_field(doc, i, "type", "NORMAL_ROM")
            if fields["operation_type"].strip().upper() in ("INVISIBLE", "RESERVED"):
                set_scatter_field(doc, i, "operation_type", "UPDATE")
        else:
            set_scatter_field(doc, i, "file_name", "NONE")
            set_scatter_field(doc, i, "is_download", "false")
    text = b"".join(doc.preamble + [line for block in doc.blocks for line in block]).decode("utf-8")
    validate_rendered_scatter(text, parts, selected_names)
    return text


def validate_rendered_scatter(text: str, parts: dict[str, dict], selected_names: list[str]) -> None:
    """Re-parse the generated scatter and enforce safety/consistency invariants."""
    doc = parse_scatter(text)
    rendered_names = [block_name(doc, i) for i in range(len(doc.blocks))]
    if rendered_names != EXPECTED_PMT_ORDER:
        fail(f"rendered scatter row order changed: {rendered_names}")
    if "MBR" not in rendered_names or "EBR1" not in rendered_names:
        fail("rendered scatter lacks MBR/EBR1 rows")
    selected = set()
    for i in range(len(doc.blocks)):
        fields = doc.fields(i)
        name = fields["partition_name"]
        part = parts[name]
        if int(fields["linear_start_addr"], 0) != part["linear_start_bytes"]:
            fail(f"rendered linear mismatch for {name}")
        if int(fields["physical_start_addr"], 0) != part["physical_start_bytes"]:
            fail(f"rendered physical mismatch for {name}")
        if int(fields["partition_size"], 0) != part["partition_size_bytes"]:
            fail(f"rendered partition_size mismatch for {name}")
        downloadable = fields["is_download"].strip().lower() == "true"
        file_value = fields["file_name"].strip()
        if downloadable:
            selected.add(name)
            if part["protected"] or name in PROTECTED_REASONS:
                fail(f"PROTECTED PARTITION {name} marked downloadable")
            if file_value != part["file"]:
                fail(f"{name} file {file_value!r} != {part['file']!r}")
            if fields["type"].strip().upper() == "NONE":
                fail(f"{name} downloadable but type NONE")
            if fields["operation_type"].strip().upper() in ("INVISIBLE", "RESERVED"):
                fail(f"{name} downloadable but operation is {fields['operation_type']}")
        else:
            if file_value.upper() != "NONE":
                fail(f"{name} not downloadable but file is {file_value!r}")
    if selected != set(selected_names):
        fail(f"scatter selection {sorted(selected)} != expected {sorted(selected_names)}")


def format_size(num: int) -> str:
    if num % (1 << 20) == 0:
        return f"{num >> 20} MiB"
    return f"{num / (1 << 20):.2f} MiB"


def install_markdown(
    parts: dict[str, dict],
    boot_images: list[dict],
    primary_sha: str,
    preserve_sha: str,
    raw_sha: str,
    live: dict,
    created: str,
    version: str,
) -> str:
    rows = []
    for name in EXPECTED_PMT_ORDER:
        part = parts[name]
        image = part["file"] or "no image (sentinel)"
        if part["protected"]:
            image = f"`{image}` (never flash)" if part["file"] else image
        else:
            image = f"`{image}`"
        native = "—" if part["native_user_start_bytes"] is None else hex(part["native_user_start_bytes"])
        if name == "PRELOADER":
            size = f"{format_size(part['image_size_bytes'] or 0)} (PMT span {format_size(part['partition_size_bytes'])})"
        elif part["image_size_bytes"] is not None:
            size = format_size(part["image_size_bytes"])
        else:
            size = format_size(part["partition_size_bytes"])
        primary = "yes" if part["download_primary"] else "no"
        preserve = "yes" if part["download_preserve"] else "no"
        reason = part["protected_reason"] or ""
        if reason:
            image += f" — {reason}"
        rows.append(
            f"| {name} | {image} | {hex(part['physical_start_bytes'])} | "
            f"{hex(part['linear_start_bytes'])} | {native} | {size} | {primary} | {preserve} |"
        )
    table = "\n".join(rows)
    boot2 = boot_images[1]
    primary_bytes = sum(parts[n]["partition_size_bytes"] for n in PRIMARY_DOWNLOAD)
    preserve_bytes = sum(parts[n]["partition_size_bytes"] for n in PRESERVE_DOWNLOAD)
    preserve_kept = [n for n in PRIMARY_DOWNLOAD if n not in PRESERVE_DOWNLOAD]
    return f"""# Y2 current-state readback flash package

Prepared {created} from the completed 2026-12-17 eMMC readback. Kernel seen over
SSH: `{live['uname'].split()[2]}`; eMMC: `{live['disk'].get('name')}`,
CID `{live['disk'].get('cid')}`, live logical disk `{live['disk']['size_bytes']:,}` bytes.
The raw native image is `{NATIVE_USER_SIZE:,}` bytes and starts at native EMMC_USER
offset 0. Its SHA-256 is `{raw_sha}`.

This package restores the readback's non-device-specific partitions. It never
writes the preloader, boot2, LK, partition tables, NVRAM, calibration, PROTECT,
SECCFG, SEC_RO or the vendor sentinel.

## Live SSH layout check

The live layout was captured read-only over Wi-Fi SSH (`ssh y2pod`). The kernel
`/dev/mmcblk0` exports the logical disk of `{LOGICAL_USER_SIZE:,}` bytes
(`{LOGICAL_USER_SIZE // 512} × 512`-byte sectors), which starts at native
EMMC_USER offset `{hex(NATIVE_USER_PREFIX)}`. The live sysfs partitions p1–p8,
their start/size, and static MBR/EBR1/EBR2/FAT-VBR/SEC_RO hashes match the raw
readback at native offsets. Evidence: `metadata/live-layout.json`.

| Partition | Image | Scatter physical | Scatter linear | Native EMMC_USER | Size | Primary | Preserve |
| --- | --- | --- | --- | --- | --- | --- | --- |
{table}

`BOOT2.bin` (`{boot2['file']}`, {format_size(boot2['size_bytes'])}) is the all-zero
EMMC_BOOT_2 readback; it is a separate 4 MiB hardware region and is not in the
PMT or any scatter. `metadata/PMT.bin` is the 1 MiB PMT page at raw offset
`{hex(NATIVE_USER_SIZE - PMT_PAGE_SIZE)}`; it is not downloaded.

## Address spaces (important)

- **Scatter `physical_start_addr`** is the logical disk offset used by the Linux
  kernel (`/dev/mmcblk0`). The live sysfs partition starts are in this space.
- **Scatter `linear_start_addr`** is the legacy DA linear address:
  `physical_start_addr + 0x1400000`.
- **Native EMMC_USER offset** (raw image and MTKClient):
  `physical_start_addr + 0xB80000` = `linear_start_addr - 0x880000`.
- EMMC_BOOT_1/2 are separate hardware boot regions, not part of the user disk.

The native user disk has a hidden `{hex(NATIVE_USER_PREFIX)}` prefix and a
`{format_size(RAW_LOGICAL_TAIL_SIZE)}` tail after the FAT partition; the PMT
sits in that tail. Those regions are not written by this package.

## What is flashed

- **Primary** (`MT6582_Android_scatter.txt`, sha256 `{primary_sha}`) selects:
  {", ".join(PRIMARY_DOWNLOAD)}. Total write size: {primary_bytes:,} bytes
  ({format_size(primary_bytes)}). This overwrites `USRDATA` and `FAT` with the
  snapshot and takes a long time for the 5.46 GiB FAT partition.
- **Preserve data** (`MT6582_preserve_data_scatter.txt`, sha256 `{preserve_sha}`)
  selects only: {", ".join(PRESERVE_DOWNLOAD)}. Total write size:
  {preserve_bytes:,} bytes ({format_size(preserve_bytes)}). It leaves
  {", ".join(preserve_kept)} unchanged.
- Every protected row stays `is_download: false` / `file_name: NONE`. Files under
  `metadata/not-for-flash/` are split for inspection and backup only; never
  select them in any flashing tool.

## SP Flash Tool

1. Verify the package: `sha256sum -c SHA256SUMS` (use `shasum -a 256 -c SHA256SUMS`
   on macOS).
2. Open SP Flash Tool, choose the **Download** tab, and select **Download Only**.
   Never use Format All + Download, Firmware Upgrade or Write Memory.
3. Load `MT6582_Android_scatter.txt` for a full snapshot restore, or
   `MT6582_preserve_data_scatter.txt` to keep data. Confirm only the rows marked
   **yes** in the table above are ticked and point at the matching image. Stop if
   the tool reports different addresses or asks to format/change the partition table.
4. Click **Download**, then connect the switched-off Y2 by USB. Wait for the green
   tick, unplug, and press Power.

The primary set includes the 5.46 GiB FAT image; with the observed legacy DA speed
of about 2.4 MB/s this can take roughly 50 minutes. Preserve data is much smaller.
Hardware flashing of this new package has not been performed by this preparation.

## Innioasis Updater CE

1. Keep the folder intact and select the package folder. If you received the
   sibling `.zip`, unpack it first. Updater CE finds
   `MT6582_Android_scatter.txt` first and recognizes the package as an overlay:
   no preloader, bootloader or partition-table row is downloadable.
2. For a normal update, use the keep-data/preserve option so it chooses
   `MT6582_preserve_data_scatter.txt`. For a full snapshot restore, choose the
   primary package and confirm the selected rows include only the **yes** rows.
3. Check that Updater CE shows the live-device address probe passing before
   confirming. It uses the same native mapping (`physical_start_addr + 0xB80000`)
   when probing the device.
4. Do not flash if any protected row is selected or if the UI reports an unknown
   layout. Host-side loader checks passed; actual USB flashing has not been run.

## MTKClient

Run from this folder after copying/providing a local MTKClient checkout (Updater CE
ships its own copy under its app resources):

```sh
python3 flash-mtkclient.py /path/to/mtkclient --check-only
python3 flash-mtkclient.py /path/to/mtkclient
python3 flash-mtkclient.py /path/to/mtkclient --keep-data
```

The script reads `manifest.json`, verifies `SHA256SUMS`, connects to the switched-off
Y2, checks the first 4 KiB at each native EMMC_USER target, asks for `YES`, writes
each image (large images in 50 MiB DA segments, like Updater CE), and verifies the
first 4 MiB after each write. `--keep-data` writes only {", ".join(PRESERVE_DOWNLOAD)}.
A wrong target signature or layout stops with nothing written. This script has
been syntax/offset checked on the host, but not run against a device.

## Included files

- Flashable split images in the package root: {", ".join(PRIMARY_DOWNLOAD)}.
- Non-flashable splits under `metadata/not-for-flash/`: `PRELOADER.bin`, `BOOT2.bin`,
  `MBR.img`, `EBR1.img`, `EBR2.img`, `PRO_INFO.img`, `NVRAM.img`, `PROTECT_F.img`,
  `PROTECT_S.img`, `SECCFG.img`, `UBOOT.img`, `SEC_RO.img`.
- `metadata/PMT.bin`, `metadata/pmt.json`, `metadata/layout.json`,
  `metadata/live-layout.json`, `manifest.json`, `SHA256SUMS`, `install.md`,
  `flash-mtkclient.py`, and the two scatter files.

This is a prepared package, not permission to flash. The device was read only over
SSH for layout evidence; no partition was written during preparation.
"""


def write_sha256sums(output: Path, parts: dict[str, dict], boot_images: list[dict]) -> None:
    """Hash every package file except SHA256SUMS and verify split-image hashes."""
    entries = {}
    for path in sorted(output.rglob("*")):
        if path.is_file() and path.name != "SHA256SUMS":
            entries[path.relative_to(output).as_posix()] = sha256_file(path)
    for part in parts.values():
        if part["file"]:
            actual = entries.get(part["file"])
            if actual != part["sha256"]:
                fail(f"written image hash mismatch for {part['file']}")
    for boot in boot_images:
        actual = entries.get(boot["file"])
        if actual != boot["sha256"]:
            fail(f"written image hash mismatch for {boot['file']}")
    lines = [f"{digest}  {rel}" for rel, digest in sorted(entries.items())]
    (output / "SHA256SUMS").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--readback", required=True, type=Path, help="readback folder")
    parser.add_argument("--live-layout", required=True, type=Path,
                        help="live SSH layout JSON")
    parser.add_argument("--output", required=True, type=Path, help="new package folder")
    parser.add_argument("--scatter-template", type=Path, default=DEFAULT_TEMPLATE,
                        help="21-row scatter template (default: cached release template)")
    parser.add_argument("--version", default=DEFAULT_VERSION,
                        help="Y2Linux version label in package manifest")
    args = parser.parse_args()

    readback = args.readback.resolve()
    output = args.output.resolve()
    live_path = args.live_layout.resolve()
    template_path = args.scatter_template.resolve()
    raw = readback / "user-full.bin"
    preloader = readback / "PRELOADER.bin"
    boot2 = readback / "BOOT2.bin"
    log_path = readback / "readback.log"
    for path in (raw, preloader, boot2, log_path, live_path, template_path, FLASH_SCRIPT_SOURCE):
        if not path.is_file():
            fail(f"missing input: {path}")
    if output.exists() and any(output.iterdir()):
        fail(f"output folder is not empty: {output}")

    entries, pmt_offset = parse_pmt(raw)
    parts = build_parts(entries)
    live = verify_live(live_path, raw, parts)

    log_lines = log_path.read_text(encoding="utf-8", errors="replace").splitlines()
    if not log_lines or log_lines[-1].strip() != "readback complete":
        fail("readback.log does not end with 'readback complete'")
    if preloader.stat().st_size != BOOT_PARTITION_SIZE:
        fail(f"{preloader} is {preloader.stat().st_size} bytes, expected {BOOT_PARTITION_SIZE}")
    if boot2.stat().st_size != BOOT_PARTITION_SIZE:
        fail(f"{boot2} is {boot2.stat().st_size} bytes, expected {BOOT_PARTITION_SIZE}")
    if raw_slice(preloader, 0, 9) != b"EMMC_BOOT":
        fail("PRELOADER.bin does not start with EMMC_BOOT")

    template = parse_scatter(template_path.read_text(encoding="utf-8"))
    validate_template(template, entries, parts)
    primary_text = render_scatter(template, parts, PRIMARY_DOWNLOAD)
    preserve_text = render_scatter(template, parts, PRESERVE_DOWNLOAD)

    output.mkdir(parents=True, exist_ok=True)
    (output / NOT_FOR_FLASH).mkdir(parents=True, exist_ok=True)
    created = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    print("hashing raw readback and boot partitions...")
    raw_sha = sha256_file(raw)
    preloader_sha = sha256_file(preloader)
    boot2_sha = sha256_file(boot2)

    print("splitting partition images...")
    for name in EXPECTED_PMT_ORDER:
        part = parts[name]
        if not part["file"]:
            continue
        dst = output / part["file"]
        if name == "PRELOADER":
            digest = copy_range_with_hash(preloader, 0, BOOT_PARTITION_SIZE, dst)
        else:
            digest = copy_range_with_hash(
                raw, part["native_user_start_bytes"],
                part["partition_size_bytes"], dst
            )
        part["sha256"] = digest
        part["image_size_bytes"] = dst.stat().st_size
        part["size_bytes"] = dst.stat().st_size
        print(f"  {name}: {part['file']} ({part['image_size_bytes']:,} bytes)")

    boot_images = [
        {
            "name": "PRELOADER",
            "file": f"{NOT_FOR_FLASH}/PRELOADER.bin",
            "region": "EMMC_BOOT_1",
            "offset_bytes": 0,
            "size_bytes": BOOT_PARTITION_SIZE,
            "pmt_vendor_span_bytes": parts["PRELOADER"]["partition_size_bytes"],
            "download": False,
            "protected": True,
            "protected_reason": PROTECTED_REASONS["PRELOADER"],
            "sha256": preloader_sha,
        },
        {
            "name": "BOOT2",
            "file": f"{NOT_FOR_FLASH}/BOOT2.bin",
            "region": "EMMC_BOOT_2",
            "offset_bytes": 0,
            "size_bytes": BOOT_PARTITION_SIZE,
            "download": False,
            "protected": True,
            "protected_reason": "EMMC_BOOT_2 boot partition readback (all zero)",
            "sha256": boot2_sha,
        },
    ]
    boot2_sha = copy_range_with_hash(boot2, 0, BOOT_PARTITION_SIZE,
                                     output / NOT_FOR_FLASH / "BOOT2.bin")
    if boot2_sha != boot_images[1]["sha256"]:
        fail("BOOT2 copy hash mismatch")

    pmt_sha = copy_range_with_hash(raw, pmt_offset, PMT_PAGE_SIZE, output / "metadata/PMT.bin")

    live_text = live_path.read_text(encoding="utf-8")
    live_sha = hashlib.sha256(live_text.encode("utf-8")).hexdigest()
    (output / "metadata/live-layout.json").write_text(live_text, encoding="utf-8")

    pmt_json = {
        "schema": "org.y2linux.readback-pmt/v1",
        "source": "user-full.bin",
        "page_offset_bytes": pmt_offset,
        "page_size_bytes": PMT_PAGE_SIZE,
        "page_sha256": pmt_sha,
        "header": PMT_MAGIC.decode("ascii"),
        "entries": [
            {
                "index": index,
                "name": name,
                "region": parts[name]["region"],
                "partition_size_bytes": parts[name]["partition_size_bytes"],
                "linear_start_bytes": parts[name]["linear_start_bytes"],
                "physical_start_bytes": parts[name]["physical_start_bytes"],
                "native_user_start_bytes": parts[name]["native_user_start_bytes"],
                "file": parts[name]["file"],
                "protected": parts[name]["protected"],
            }
            for index, name in enumerate(EXPECTED_PMT_ORDER)
        ],
    }
    (output / "metadata/pmt.json").write_text(json.dumps(pmt_json, indent=2) + "\n",
                                               encoding="utf-8")

    primary_sha = hashlib.sha256(primary_text.encode("utf-8")).hexdigest()
    preserve_sha = hashlib.sha256(preserve_text.encode("utf-8")).hexdigest()
    (output / "MT6582_Android_scatter.txt").write_text(primary_text, encoding="utf-8")
    (output / "MT6582_preserve_data_scatter.txt").write_text(preserve_text, encoding="utf-8")

    addressing = {
        "logical_sector_bytes": 512,
        "native_emmc_user_bytes": NATIVE_USER_SIZE,
        "logical_emmc_user_bytes": LOGICAL_USER_SIZE,
        "logical_disk_size_sectors": LOGICAL_USER_SIZE // 512,
        "native_user_size_sectors": NATIVE_USER_SIZE // 512,
        "logical_to_native_user_offset_bytes": NATIVE_USER_PREFIX,
        "legacy_scatter_offset_bytes": LEGACY_USER_BASE,
        "da_non_user_prefix_bytes": DA_NON_USER_PREFIX,
        "excluded_native_tail_bytes": RAW_LOGICAL_TAIL_SIZE,
        "scatter_physical_semantics": "logical disk offset (/dev/mmcblk0 physical_start_addr)",
        "scatter_linear_semantics": "legacy DA linear address = physical_start_addr + 0x1400000",
        "mtkclient_native_semantics": "raw EMMC_USER offset = physical_start_addr + 0xB80000 = linear_start_addr - 0x880000",
    }
    layout = {
        "schema": "org.y2linux.readback-layout/v1",
        "created_utc": created,
        "version": args.version,
        "board": "Y2 eastaeon82_wet_kk",
        "platform": "MT6582",
        "kernel_version": live["uname"].split()[2],
        "readback": {
            "log_last_line": "readback complete",
            "user_full": {"size_bytes": raw.stat().st_size, "sha256": raw_sha},
            "boot1": {"size_bytes": BOOT_PARTITION_SIZE, "sha256": preloader_sha},
            "boot2": {"size_bytes": BOOT_PARTITION_SIZE, "sha256": boot2_sha},
            "pmt_page_offset_bytes": pmt_offset,
            "pmt_page_sha256": pmt_sha,
        },
        "live_layout": {
            "file": "metadata/live-layout.json",
            "sha256": live_sha,
            "captured_at_utc": live.get("captured_at_utc"),
            "transport": live.get("transport"),
            "uname": live.get("uname"),
            "disk": live.get("disk"),
        },
        "addressing": addressing,
        "excluded_regions": {
            "native_prefix": {"start": 0, "end": NATIVE_USER_PREFIX},
            "native_tail": {
                "start": NATIVE_USER_PREFIX + LOGICAL_USER_SIZE,
                "end": NATIVE_USER_SIZE,
                "pmt_page_start": pmt_offset,
                "pmt_page_size": PMT_PAGE_SIZE,
            },
        },
        "partitions": [parts[name] for name in EXPECTED_PMT_ORDER],
        "boot_images": boot_images,
        "profiles": {
            "MT6582_Android_scatter.txt": {
                "sha256": primary_sha,
                "selected_partitions": PRIMARY_DOWNLOAD,
                "downloadable_bytes": sum(parts[n]["partition_size_bytes"] for n in PRIMARY_DOWNLOAD),
            },
            "MT6582_preserve_data_scatter.txt": {
                "sha256": preserve_sha,
                "selected_partitions": PRESERVE_DOWNLOAD,
                "downloadable_bytes": sum(parts[n]["partition_size_bytes"] for n in PRESERVE_DOWNLOAD),
            },
        },
        "scatter_template_sha256": sha256_file(template_path),
    }
    (output / "metadata/layout.json").write_text(json.dumps(layout, indent=2) + "\n",
                                                 encoding="utf-8")

    manifest = {
        "schema": "org.y2linux.readback-package/v1",
        "name": f"Y2Linux {args.version} current-state readback 2026-12-17",
        "release_version": args.version,
        "rootfs_version": None,
        "kernel_version": live["uname"].split()[2],
        "hardware_compatibility": {
            "vendor": "Innioasis",
            "board": "Y2 eastaeon82_wet_kk",
            "soc": "MT6582",
            "emmc_name": live["disk"].get("name"),
            "emmc_cid": live["disk"].get("cid"),
            "logical_user_capacity_bytes": LOGICAL_USER_SIZE,
            "logical_user_sectors": LOGICAL_USER_SIZE // 512,
            "native_user_capacity_bytes": NATIVE_USER_SIZE,
        },
        "created_utc": created,
        "status": "prepared from verified readback; host-side checks only; hardware flash not tested",
        "readback": {
            "log_last_line": "readback complete",
            "user_full": {"size_bytes": raw.stat().st_size, "sha256": raw_sha},
            "boot1": {"size_bytes": BOOT_PARTITION_SIZE, "sha256": preloader_sha},
            "boot2": {"size_bytes": BOOT_PARTITION_SIZE, "sha256": boot2_sha},
            "pmt_page_offset_bytes": pmt_offset,
            "pmt_page_sha256": pmt_sha,
        },
        "live_layout": {
            "file": "metadata/live-layout.json",
            "sha256": live_sha,
            "captured_at_utc": live.get("captured_at_utc"),
            "transport": live.get("transport"),
        },
        "addressing": addressing,
        "partitions": [parts[name] for name in EXPECTED_PMT_ORDER],
        "boot_images": boot_images,
        "primary_scatter": "MT6582_Android_scatter.txt",
        "preserve_scatter": "MT6582_preserve_data_scatter.txt",
        "primary_download": PRIMARY_DOWNLOAD,
        "preserve_download": PRESERVE_DOWNLOAD,
        "protected_partitions": sorted(PROTECTED_REASONS) + ["BOOT2", "PMT"],
        "profiles": layout["profiles"],
        "mtkclient": {
            "script": "flash-mtkclient.py",
            "addressing": "native EMMC_USER offsets",
            "default_profile": "primary",
            "keep_data_profile": "preserve",
            "preflight": "first 4 KiB per target at native offsets",
            "write_segment_bytes": 50 << 20,
            "verify_first_bytes": 4 << 20,
        },
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n",
                                           encoding="utf-8")

    shutil.copyfile(FLASH_SCRIPT_SOURCE, output / "flash-mtkclient.py")
    (output / "flash-mtkclient.py").chmod(0o755)
    (output / "install.md").write_text(
        install_markdown(parts, boot_images, primary_sha, preserve_sha, raw_sha,
                         live, created, args.version),
        encoding="utf-8",
    )
    (output / NOT_FOR_FLASH / "DO-NOT-FLASH.txt").write_text(
        "These files are split from the readback for inspection and archival only.\n"
        "They are never marked downloadable in any scatter and must not be written to a device.\n"
        "Included: PRELOADER.bin, BOOT2.bin, MBR.img, EBR1.img, EBR2.img, PRO_INFO.img, "
        "NVRAM.img, PROTECT_F.img, PROTECT_S.img, SECCFG.img, UBOOT.img, SEC_RO.img.\n",
        encoding="utf-8",
    )

    print("hashing package files and verifying written image hashes...")
    write_sha256sums(output, parts, boot_images)
    print(f"package ready: {output}")
    print(f"primary: {', '.join(PRIMARY_DOWNLOAD)}")
    print(f"preserve: {', '.join(PRESERVE_DOWNLOAD)}")
    print(f"protected splits: {NOT_FOR_FLASH}/; never downloadable")
    return 0


if __name__ == "__main__":
    sys.exit(main())
