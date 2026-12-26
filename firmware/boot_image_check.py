#!/usr/bin/env python3
"""Byte-level verification of an Iridium BOOTIMG/RECOVERY pair.

The package manifest, checksum list and ZIP can all agree even when a boot
image header still describes the previous ramdisk.  This module reads the
image bytes themselves so that the package builder fails on a stale header,
a truncated payload, a broken gzip stream or a missing initramfs member.

The boot/recovery image is the legacy MTK Android layout: a 2048-byte header,
a 512-byte MTK wrapper around the kernel, a 512-byte MTK wrapper around the
gzip ramdisk, and optional second/trailing data.  The header's size fields
include those 512-byte wrappers; payload starts are page-aligned.

Only standard-library modules are used.  ``verify`` raises ``CheckError`` on
the first failure; the command-line form prints every failure and exits 1.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import sys
import zipfile
import zlib
from dataclasses import dataclass
from pathlib import Path

# The panel/board layout this package targets.  The boot header's addresses
# are part of the boot contract, not free-form metadata.
PAGE = 2048
KERNEL_ADDR = 0x10008000
RAMDISK_ADDR = 0x11000000
SECOND_ADDR = 0x10F00000
TAGS_ADDR = 0x10000100
# ARM zImage's magic sits at offset 0x24; a non-zImage payload cannot be
# booted by the device's LK even when its size fields look right.
ZIMAGE_MAGIC = b"\x18\x28\x6f\x01"
INITRAMFS_CHANGED = {
    "init",
    "etc/y2linux/update-trust.json",
    "etc/y2linux/update-compat.json",
    "sbin/reborn-splash",
    "sbin/y2-offline-charge",
}


class CheckError(Exception):
    """A boot-image invariant that the bytes do not satisfy."""


def align(value: int, page: int = PAGE) -> int:
    """Round *value* up to the next *page* boundary."""
    return (value + page - 1) // page * page


def u32(raw: bytes, offset: int) -> int:
    """Read a little-endian u32, with a clear error when it is out of range."""
    if offset < 0 or offset + 4 > len(raw):
        raise CheckError(f"u32 at {offset:#x} is outside {len(raw)} bytes")
    return struct.unpack_from("<I", raw, offset)[0]


@dataclass
class Member:
    """One newc cpio member and the header fields needed to compare it."""

    name: str
    mode: int
    uid: int
    gid: int
    nlink: int
    mtime: int
    data: bytes


def parse_cpio(blob: bytes) -> list[Member]:
    """Parse a complete newc archive, including its zero-padded trailer.

    The parser rejects truncated headers or data, nonzero alignment padding,
    duplicate names and any bytes after the trailer.  It returns names in
    archive order; ``TRAILER!!!`` is included so callers can check the end.
    """
    position = 0
    members: list[Member] = []
    seen: set[str] = set()
    while True:
        header = blob[position:position + 110]
        if len(header) != 110:
            raise CheckError(f"cpio header truncated at {position:#x}")
        if header[:6] != b"070701":
            raise CheckError(f"cpio magic at {position:#x} is {header[:6]!r}, not newc")
        try:
            fields = [int(header[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        except ValueError as exc:
            raise CheckError(f"cpio field at {position:#x}: {exc}") from exc
        _ino, mode, uid, gid, nlink, mtime, size = fields[:7]
        namesize = fields[11]
        name_start = position + 110
        name_end = name_start + namesize
        if namesize == 0 or name_end > len(blob):
            raise CheckError(f"cpio name at {position:#x} is invalid")
        raw_name = blob[name_start:name_end]
        if not raw_name.endswith(b"\0"):
            raise CheckError(f"cpio name at {position:#x} is not NUL terminated")
        try:
            name = raw_name[:-1].decode("utf-8")
        except UnicodeDecodeError as exc:
            raise CheckError(f"cpio name at {position:#x} is not UTF-8") from exc
        data_start = align(name_end, 4)
        data_end = data_start + size
        if data_end > len(blob):
            raise CheckError(f"cpio data for {name!r} runs past the archive")
        if any(blob[name_end:data_start]):
            raise CheckError(f"cpio name padding for {name!r} is not zero")
        if data_end % 4 and any(blob[data_end:align(data_end, 4)]):
            raise CheckError(f"cpio data padding for {name!r} is not zero")
        if name in seen:
            raise CheckError(f"cpio member {name!r} occurs twice")
        seen.add(name)
        members.append(Member(name, mode, uid, gid, nlink, mtime, blob[data_start:data_end]))
        position = align(data_end, 4)
        if name == "TRAILER!!!":
            if size:
                raise CheckError("cpio trailer has data")
            if any(blob[position:]):
                raise CheckError("cpio has nonzero bytes after TRAILER!!!")
            return members


@dataclass
class BootImage:
    """A decoded boot/recovery image and the wrapper boundaries it declares."""

    path: Path
    raw: bytes
    page: int
    kernel_size: int
    ramdisk_size: int
    second_size: int
    kernel_addr: int
    ramdisk_addr: int
    second_addr: int
    tags_addr: int
    kernel: bytes
    ramdisk: bytes
    second: bytes
    kernel_wrapper: bytes
    ramdisk_wrapper: bytes
    second_wrapper: bytes
    members: list[Member]
    tail: bytes


FDT_MAGIC = b"\xd0\x0d\xfe\xed"
INITRD_BASE = 0x84000000


def fdt_initrd_end(kernel: bytes) -> tuple[int, int]:
    """Return (value, kernel offset) of /chosen/linux,initrd-end in the
    single valid flattened device tree appended to the kernel."""
    found: list[tuple[int, int]] = []
    start = 0
    while True:
        at = kernel.find(FDT_MAGIC, start)
        if at < 0:
            break
        start = at + 1
        if at + 40 > len(kernel):
            continue
        magic, total, off_st, off_str, _rsv, ver, last, _cpu, size_str, size_st = \
            struct.unpack_from(">10I", kernel, at)
        if (magic != 0xD00DFEED or total < 40 or at + total > len(kernel) or
                ver < 16 or last > 17 or off_st < 40 or off_str < 40 or
                off_st + size_st > total or off_str + size_str > total):
            continue
        fdt = kernel[at:at + total]
        pos, end, path, prop = off_st, total, [], None
        try:
            while pos + 4 <= end:
                tok = struct.unpack_from(">I", fdt, pos)[0]
                pos += 4
                if tok == 1:
                    nul = fdt.index(b"\0", pos)
                    if nul >= end:
                        raise ValueError
                    path.append(fdt[pos:nul].decode("utf-8"))
                    pos = (nul + 4) & ~3
                elif tok == 2:
                    if not path:
                        raise ValueError
                    path.pop()
                elif tok == 3:
                    if pos + 8 > end:
                        raise ValueError
                    plen, noff = struct.unpack_from(">II", fdt, pos)
                    pos += 8
                    if pos + plen > end or noff >= size_str:
                        raise ValueError
                    nul = fdt.index(b"\0", off_str + noff)
                    pname = fdt[off_str + noff:nul].decode("ascii")
                    if path == ["", "chosen"] and pname == "linux,initrd-end":
                        if plen != 4 or prop is not None:
                            raise ValueError
                        prop = (struct.unpack_from(">I", fdt, pos)[0], at + pos)
                    pos = (pos + plen + 3) & ~3
                elif tok == 4:
                    continue
                elif tok == 9:
                    break
                else:
                    raise ValueError
        except (ValueError, UnicodeError, struct.error):
            continue
        if prop is not None:
            found.append(prop)
    if len(found) != 1:
        raise ValueError(f"expected one appended FDT with /chosen/linux,initrd-end, found {len(found)}")
    return found[0]


def parse_boot(path: Path) -> BootImage:
    """Parse and check one legacy MTK Android boot/recovery image."""
    raw = path.read_bytes()
    if len(raw) < PAGE:
        raise CheckError(f"{path}: file is only {len(raw)} bytes")
    if raw[:8] != b"ANDROID!":
        raise CheckError(f"{path}: magic {raw[:8]!r}, not ANDROID!")
    ks, kernel_addr, rs, ramdisk_addr, ss, second_addr, tags, page = struct.unpack_from("<8I", raw, 8)
    if page != PAGE:
        raise CheckError(f"{path}: page_size {page}, expected {PAGE}")
    if not ks or not rs:
        raise CheckError(f"{path}: empty kernel ({ks}) or ramdisk ({rs})")
    for field, actual, wanted in (
        ("kernel_addr", kernel_addr, KERNEL_ADDR),
        ("ramdisk_addr", ramdisk_addr, RAMDISK_ADDR),
        ("second_addr", second_addr, SECOND_ADDR),
        ("tags_addr", tags, TAGS_ADDR),
    ):
        if actual != wanted:
            raise CheckError(f"{path}: {field} {actual:#x}, expected {wanted:#x}")
    kernel_off = page
    ramdisk_off = page + align(ks)
    second_off = ramdisk_off + align(rs)
    if any(offset % page for offset in (kernel_off, ramdisk_off, second_off)):
        raise CheckError(f"{path}: a payload start is not page aligned")
    if second_off + ss > len(raw):
        raise CheckError(f"{path}: payloads end at {second_off + ss:#x}, beyond {len(raw):#x}")
    kernel_wrapper = raw[kernel_off:kernel_off + ks]
    ramdisk_wrapper = raw[ramdisk_off:ramdisk_off + rs]
    second_wrapper = raw[second_off:second_off + ss]
    if len(kernel_wrapper) != ks or len(ramdisk_wrapper) != rs:
        raise CheckError(f"{path}: payload is shorter than its header size")
    for label, wrapper, tag in (
        ("kernel", kernel_wrapper, b"KERNEL"),
        ("ramdisk", ramdisk_wrapper, b"RECOVERY" if path.name.upper().startswith("RECOVERY") else b"ROOTFS"),
    ):
        if len(wrapper) < 512 or wrapper[:4] != b"\x88\x16\x88\x58":
            raise CheckError(f"{path}: {label} MTK wrapper magic is invalid")
        if u32(wrapper, 4) != len(wrapper) - 512:
            raise CheckError(f"{path}: {label} MTK size {u32(wrapper, 4)} != {len(wrapper) - 512}")
        if wrapper[8:40].rstrip(b"\0") != tag:
            raise CheckError(f"{path}: {label} MTK tag is not {tag!r}")
        if any(byte != 0xFF for byte in wrapper[40:512]):
            raise CheckError(f"{path}: {label} MTK reserved bytes are not 0xFF")
    kernel = kernel_wrapper[512:]
    ramdisk = ramdisk_wrapper[512:]
    second = second_wrapper
    if kernel[0x24:0x28] != ZIMAGE_MAGIC:
        raise CheckError(f"{path}: kernel lacks the ARM zImage magic at 0x24")
    # The header ID is SHA1(kernel + kernel_size + ramdisk + ramdisk_size +
    # second + second_size).  The MTK wrappers are part of those payloads.
    digest = hashlib.sha1()
    for payload in (kernel_wrapper, ramdisk_wrapper, second_wrapper):
        digest.update(payload)
        digest.update(struct.pack("<I", len(payload)))
    header_id = raw[576:608]
    if header_id[:20] != digest.digest():
        raise CheckError(f"{path}: header SHA-1 does not match its payloads")
    stream = zlib.decompressobj(16 + zlib.MAX_WBITS)
    try:
        cpio = stream.decompress(ramdisk) + stream.flush()
    except zlib.error as exc:
        raise CheckError(f"{path}: ramdisk gzip: {exc}") from exc
    if not stream.eof:
        raise CheckError(f"{path}: ramdisk gzip stream is incomplete")
    if stream.unused_data:
        raise CheckError(f"{path}: ramdisk has trailing compressed bytes")
    members = parse_cpio(cpio)
    try:
        initrd_end, _ = fdt_initrd_end(kernel)
    except ValueError as exc:
        raise CheckError(f"{path}: {exc}") from exc
    expected_end = INITRD_BASE + len(ramdisk)
    if initrd_end != expected_end:
        raise CheckError(f"{path}: kernel initrd-end {initrd_end:#x} does not match "
                         f"{len(ramdisk)}-byte ramdisk (wanted {expected_end:#x})")
    tail = raw[second_off + align(ss):]
    if any(tail):
        raise CheckError(f"{path}: nonzero bytes after the declared payloads")
    return BootImage(path, raw, page, ks, rs, ss, kernel_addr, ramdisk_addr, second_addr, tags,
                     kernel, ramdisk, second, kernel_wrapper, ramdisk_wrapper, second_wrapper,
                     members, tail)


def _metadata(member: Member) -> tuple[int, int, int, int, int]:
    """The cpio fields that must not change during a repack."""
    return member.mode, member.uid, member.gid, member.nlink, member.mtime


USER_DEBUG_SLOW = b"user_debug=31"
USER_DEBUG_FAST = b"user_debug=0 "


def kernel_cmdline_fix(source: bytes, built: bytes) -> bool:
    """True when built is source with exactly the user_debug token lowered.

    The token sits in the appended device tree's /chosen/bootargs. Swapping
    it for an equal-length token keeps every offset and the FDT size intact;
    no other kernel byte may differ. This is the only kernel change the
    package builder is allowed to make.
    """
    if source.count(USER_DEBUG_SLOW) != 1:
        return False
    return built == source.replace(USER_DEBUG_SLOW, USER_DEBUG_FAST, 1)


def kernel_boot_fix(source: bytes, built: bytes, built_ramdisk_len: int) -> bool:
    """True when built is source with only the allowed boot fixes: the
    user_debug token lowered and /chosen/linux,initrd-end moved to the new
    ramdisk end.  No other kernel byte may differ."""
    if len(source) != len(built):
        return False
    try:
        _src_end, src_off = fdt_initrd_end(source)
        out_end, out_off = fdt_initrd_end(built)
    except ValueError:
        return False
    if src_off != out_off or out_end != INITRD_BASE + built_ramdisk_len:
        return False
    slow = source.count(USER_DEBUG_SLOW)
    if slow > 1:
        return False
    variants = [bytes(source)]
    if slow == 1:
        variants.append(source.replace(USER_DEBUG_SLOW, USER_DEBUG_FAST, 1))
    target = INITRD_BASE + built_ramdisk_len
    for candidate in variants:
        expected = bytearray(candidate)
        struct.pack_into(">I", expected, src_off, target)
        if bytes(expected) == built:
            return True
    return False


def _compare(source: BootImage, built: BootImage, label: str) -> list[str]:
    """Compare source and repacked bytes at every layer and return failures."""
    errors: list[str] = []
    if source.page != built.page:
        errors.append(f"{label}: page size changed")
    for field in ("kernel_addr", "ramdisk_addr", "second_addr", "tags_addr"):
        if getattr(source, field) != getattr(built, field):
            errors.append(f"{label}: {field} changed")
    if source.kernel != built.kernel:
        if not kernel_boot_fix(source.kernel, built.kernel, len(built.ramdisk)):
            errors.append(f"{label}: kernel payload changed (only the user_debug token "
                          "and /chosen/linux,initrd-end may change)")
    if source.second != built.second:
        errors.append(f"{label}: second payload changed")
    if source.tail != built.tail:
        errors.append(f"{label}: trailing bytes changed")
    src = {m.name: m for m in source.members}
    out = {m.name: m for m in built.members}
    missing = sorted(set(src) - set(out))
    added = sorted(set(out) - set(src))
    if missing:
        errors.append(f"{label}: ramdisk members dropped: {missing}")
    if added:
        errors.append(f"{label}: ramdisk members added: {added}")
    changed = sorted(name for name in set(src) & set(out) if src[name].data != out[name].data)
    unexpected = sorted(set(changed) - INITRAMFS_CHANGED)
    if unexpected:
        errors.append(f"{label}: unexpected ramdisk content changed: {unexpected}")
    for name in sorted(set(src) & set(out)):
        if _metadata(src[name]) != _metadata(out[name]):
            errors.append(f"{label}: cpio metadata changed for {name}")
    if [m.name for m in source.members] != [m.name for m in built.members]:
        errors.append(f"{label}: cpio member order changed")
    if "init" not in out or out["init"].mode != 0o100755 or not out["init"].data.startswith(b"#!"):
        errors.append(f"{label}: init is missing or not an executable script")
    elif "init" in src and src["init"].data != out["init"].data:
        try:
            sys.path.insert(0, str(Path(__file__).resolve().parent))
            import iridium_channel
            if out["init"].data != iridium_channel.patch_init(src["init"].data):
                errors.append(f"{label}: init is not the Iridium self-heal init")
        except Exception as exc:
            errors.append(f"{label}: cannot check the Iridium init transform: {exc}")
    splash = out.get("sbin/reborn-splash")
    if splash is None:
        errors.append(f"{label}: sbin/reborn-splash is missing")
    elif splash.mode != 0o100755 or len(splash.data) < 52 or splash.data[:4] != b"\x7fELF" \
            or splash.data[4:6] != b"\x01\x01" or struct.unpack_from("<H", splash.data, 18)[0] != 40:
        errors.append(f"{label}: sbin/reborn-splash is not a 32-bit ARM ELF")
    else:
        try:
            sys.path.insert(0, str(Path(__file__).resolve().parent / "poc"))
            import patch_reborn_splash
            allowed = [patch_reborn_splash.patch_bytes(src["sbin/reborn-splash"].data)]
            # Single-firmware packages replace the splash with the built
            # iridium-splash program (make-flash-package.py), so accept that
            # exact binary as well when the tree has it.
            custom = Path(__file__).resolve().parent / "poc" / "iridium-splash"
            if custom.is_file():
                allowed.append(custom.read_bytes())
            full = Path(__file__).resolve().parent / "poc" / "iridium-splash-full"
            if full.is_file():
                allowed.append(full.read_bytes())
            if splash.data not in allowed:
                errors.append(f"{label}: sbin/reborn-splash is not the pipeline's patched source")
        except Exception as exc:
            errors.append(f"{label}: cannot check the splash transform: {exc}")
    charger = out.get("sbin/y2-offline-charge")
    built_charger = Path(__file__).resolve().parent / "poc" / "iridium-offline-charge"
    if charger is None:
        errors.append(f"{label}: sbin/y2-offline-charge is missing")
    elif built_charger.is_file() and charger.data != built_charger.read_bytes():
        errors.append(f"{label}: sbin/y2-offline-charge is not the Classic charging program")
    try:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import iridium_channel
        src_trust = json.loads(src["etc/y2linux/update-trust.json"].data)
        out_trust = json.loads(out["etc/y2linux/update-trust.json"].data)
        if out_trust != iridium_channel.trust(src_trust):
            errors.append(f"{label}: update-trust is not the source trust plus Iridium's key")
        src_compat = json.loads(src["etc/y2linux/update-compat.json"].data)
        out_compat = json.loads(out["etc/y2linux/update-compat.json"].data)
        if {k: v for k, v in src_compat.items() if k != "sequence"} != \
                {k: v for k, v in out_compat.items() if k != "sequence"}:
            errors.append(f"{label}: update-compat changed outside sequence")
    except Exception as exc:
        errors.append(f"{label}: cannot check update metadata: {exc}")
    if source.raw == built.raw:
        errors.append(f"{label}: repack produced no change")
    return errors


def _check_manifest(built: Path) -> list[str]:
    """Check the records a flasher reads, including the recovery exception.

    The upstream manifest has no RECOVERY entry in ``payloads``; its canonical
    record is the top-level ``recovery_image``.  The generated mtkclient script
    is checked separately so that a consumer cannot skip RECOVERY silently.
    """
    errors: list[str] = []
    try:
        manifest = json.loads((built / "manifest.json").read_text())
    except (OSError, ValueError) as exc:
        return [f"manifest: {exc}"]
    rows = {row.get("target_partition"): row for row in manifest.get("payloads", [])}
    recovery = manifest.get("recovery_image")
    if recovery is not None:
        if not isinstance(recovery, dict):
            errors.append("manifest: recovery_image is not an object")
        else:
            if recovery.get("file") != "RECOVERY.img":
                errors.append(f"manifest: recovery_image.file is {recovery.get('file')!r}")
            if recovery.get("target_partition") != "RECOVERY":
                errors.append(f"manifest: recovery_image.target_partition is {recovery.get('target_partition')!r}")
    for part in ("BOOTIMG", "RECOVERY"):
        data = (built / f"{part}.img").read_bytes()
        row = rows.get(part)
        if row is None:
            if part == "RECOVERY":
                recovery = manifest.get("recovery_image")
                if not recovery:
                    errors.append("manifest: RECOVERY has neither a payload row nor recovery_image")
                    continue
                row = {"raw": recovery, "spft": recovery}
            else:
                errors.append(f"manifest: no {part} record")
                continue
        digest = hashlib.sha256(data).hexdigest()
        for key in ("raw", "spft"):
            record = row.get(key)
            if not record:
                errors.append(f"manifest: {part}.{key} is missing")
            elif int(record.get("size_bytes", -1)) != len(data):
                errors.append(f"manifest: {part}.{key} size is {record.get('size_bytes')}, expected {len(data)}")
            elif record.get("sha256") != digest:
                errors.append(f"manifest: {part}.{key} sha256 does not match")
    script = built / "flash-mtkclient.py"
    if script.is_file():
        text = script.read_text()
        for part in ("BOOTIMG", "RECOVERY"):
            data = (built / f"{part}.img").read_bytes()
            match = re.search(rf"{part}\s+{part}\.img\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+boot$",
                              text, re.MULTILINE)
            if not match:
                errors.append(f"flash-mtkclient.py: no {part} boot row")
            elif int(match.group(1), 16) != len(data):
                errors.append(f"flash-mtkclient.py: {part} size 0x{match.group(1)} != {len(data):#x}")
    else:
        errors.append("flash-mtkclient.py is missing")
    return errors


def _check_zip(built: Path, zip_path: Path | None) -> list[str]:
    """Check the first-flash ZIP against the folder and its checksum list."""
    if zip_path is None:
        return []
    if not zip_path.is_file():
        return [f"ZIP is missing: {zip_path}"]
    try:
        lines = (built / "SHA256SUMS").read_text().splitlines()
    except OSError as exc:
        return [f"SHA256SUMS: {exc}"]
    errors: list[str] = []
    try:
        with zipfile.ZipFile(zip_path) as archive:
            names = set(archive.namelist())
            expected = {f"{built.name}/{line.split('  ', 1)[1]}" for line in lines}
            expected.add(f"{built.name}/SHA256SUMS")
            if names != expected:
                errors.append(f"ZIP: entries {sorted(names)} != {sorted(expected)}")
            for line in lines:
                digest, rel = line.split("  ", 1)
                member = f"{built.name}/{rel}"
                if member not in names:
                    errors.append(f"ZIP: missing {member}")
                    continue
                if hashlib.sha256(archive.read(member)).hexdigest() != digest:
                    errors.append(f"ZIP: checksum differs for {member}")
            if f"{built.name}/manifest.json" not in names:
                errors.append("ZIP: manifest.json is missing")
            elif archive.read(f"{built.name}/manifest.json") != (built / "manifest.json").read_bytes():
                errors.append("ZIP: manifest.json differs from the folder")
    except (OSError, ValueError, zipfile.BadZipFile) as exc:
        return [f"ZIP: {exc}"]
    return errors


def verify_images(built: Path) -> None:
    """Validate boot-image bytes without requiring a pre-repack source folder.

    This is for package writers that copy an existing release's boot images
    byte-for-byte, such as the owner-key first-install builder.  It checks the
    image structures and the two image rows in SHA256SUMS; the Iridium package
    builder additionally uses :func:`verify` to compare the source ramdisk.
    """
    errors: list[str] = []
    for part in ("BOOTIMG", "RECOVERY"):
        try:
            image = parse_boot(built / f"{part}.img")
        except (OSError, CheckError) as exc:
            errors.append(f"{part}: {exc}")
            continue
        by_name = {member.name: member for member in image.members}
        init = by_name.get("init")
        splash = by_name.get("sbin/reborn-splash")
        if init is None or init.mode != 0o100755 or not init.data.startswith(b"#!"):
            errors.append(f"{part}: init is missing or not an executable script")
        if splash is None or splash.mode != 0o100755 or splash.data[:4] != b"\x7fELF":
            errors.append(f"{part}: sbin/reborn-splash is missing or not an ELF")
    try:
        lines = (built / "SHA256SUMS").read_text().splitlines()
    except OSError as exc:
        errors.append(f"SHA256SUMS: {exc}")
    else:
        for part in ("BOOTIMG", "RECOVERY"):
            if not any(line.endswith(f"  {part}.img") for line in lines):
                errors.append(f"SHA256SUMS: {part}.img is not listed")
            else:
                data = (built / f"{part}.img").read_bytes()
                digest = hashlib.sha256(data).hexdigest()
                if not any(line.startswith(digest + "  ") and line.endswith(f"  {part}.img")
                           for line in lines):
                    errors.append(f"SHA256SUMS: {part}.img checksum does not match")
    if errors:
        raise CheckError("\n".join(errors))


def verify(source: Path, built: Path, zip_path: Path | None = None) -> None:
    """Verify both images, their source comparison, manifest and optional ZIP.

    Raises CheckError with every failure joined by newlines.  The caller can
    use the source release folder and the built first-flash folder directly;
    no files are written.
    """
    errors: list[str] = []
    for part in ("BOOTIMG", "RECOVERY"):
        try:
            src = parse_boot(source / f"{part}.img")
            out = parse_boot(built / f"{part}.img")
        except (OSError, CheckError) as exc:
            errors.append(f"{part}: {exc}")
            continue
        errors.extend(_compare(src, out, part))
    errors.extend(_check_manifest(built))
    errors.extend(_check_zip(built, zip_path))
    try:
        lines = (built / "SHA256SUMS").read_text().splitlines()
    except OSError as exc:
        errors.append(f"SHA256SUMS: {exc}")
    else:
        for line in lines:
            digest, rel = line.split("  ", 1)
            path = built / rel
            if not path.is_file():
                errors.append(f"SHA256SUMS: missing {rel}")
            elif hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                errors.append(f"SHA256SUMS: checksum differs for {rel}")
        for part in ("BOOTIMG", "RECOVERY"):
            if not any(line.endswith(f"  {part}.img") for line in lines):
                errors.append(f"SHA256SUMS: {part}.img is not listed")
    if errors:
        raise CheckError("\n".join(errors))


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; print each failure and return 1."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--source", required=True, type=Path,
                        help="release folder containing BOOTIMG.img and RECOVERY.img")
    parser.add_argument("--built", required=True, type=Path,
                        help="first-flash folder containing BOOTIMG.img and RECOVERY.img")
    parser.add_argument("--zip", type=Path, help="the first-flash ZIP beside the folder")
    args = parser.parse_args(argv)
    try:
        verify(args.source, args.built, args.zip)
    except CheckError as exc:
        for line in str(exc).splitlines():
            print(f"FAIL {line}", file=sys.stderr)
        return 1
    print(f"PASS {args.built / 'BOOTIMG.img'}: header, payloads, gzip, cpio and source set")
    print(f"PASS {args.built / 'RECOVERY.img'}: header, payloads, gzip, cpio and source set")
    print("PASS manifest, flash-mtkclient rows, SHA256SUMS" + (", ZIP" if args.zip else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
