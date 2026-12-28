"""Iridium's own update channel, built into every Iridium image.

Y2Linux updates itself over the air: Reborn's Check for Updates fetches a
signed manifest from the channel in /etc/y2linux/update-channel.json, the
running system checks its signature against /etc/y2linux/update-trust.json,
writes the package's recovery image, and the recovery (which checks the
package again against the trust list in its own initramfs) replaces the
system and boot images. /data is kept.

An Iridium player must not take a plain Y2Linux package: it would replace
Iridium's system image with the stock one. So an Iridium image

- points its channel at Iridium's releases (CHANNEL_URL), where every
  Y2Linux release is published again with Iridium in it;
- trusts Iridium's release key besides the Y2Linux keys, in the system image
  and in the initramfs of BOOTIMG and RECOVERY (the recovery that installs an
  Iridium package is the one inside that package, so it knows the key);
- numbers its release sequence as the Y2Linux sequence plus Iridium's
  revision (1-99), so every Iridium build is newer than the Y2Linux release
  it is made from and older than the next one.

The private key never enters an image or the repository; see
make-flash-package.py --update-key.
"""
from __future__ import annotations

import gzip
import importlib.util
import json
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CHANNEL_URL = "https://github.com/ryan-specter/y2linux-vpod/releases/latest/download/manifest.json"
REDIRECT_HOSTS = ["github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com"]
KEY_ID = "iridium-release-20261201"
PUBLIC_KEY_FILE = HERE / "iridium-release.pub"
# The platform's own build tools (the boot image writer and the update
# packager), copied into the build cache: tools/build/bootimage.py and
# tools/update/package.py of the platform source the release was built from.
UPDATE_TOOLS = Path(os.environ.get("IRIDIUM_Y2LINUX_TOOLS", HERE / ".cache" / "y2linux" / "tools"))
TRUST = "etc/y2linux/update-trust.json"
COMPAT = "etc/y2linux/update-compat.json"
VERSIONS = "etc/y2linux/versions.json"
CHANNEL = "etc/y2linux/update-channel.json"
FDT_MAGIC = b"\xd0\x0d\xfe\xed"
INITRD_BASE = 0x84000000

# Self-heal hook in the initramfs /init.  A failed read-only preflight or an
# unclean filesystem must not stop the boot before e2fsck can repair it.
INIT_HELPER_ANCHOR = "y2_stage initramfs\n"
INIT_HELPER = """y2_fsck_repair() {
    # Safe automatic repairs first.  An Iridium internal partition is
    # already identity-validated; a failed check escalates to a full e2fsck
    # repair once, then rechecks, instead of stopping at the rescue screen.
    e2fsck -p \"$1\" > /dev/kmsg 2>&1
    rc=$?
    [ \"$rc\" -le 1 ] && return 0
    echo \"<3>Y2SELFHEAL: e2fsck -p rc=$rc on $1; running e2fsck -y\" > /dev/kmsg
    e2fsck -y \"$1\" > /dev/kmsg 2>&1
    rc=$?
    if [ \"$rc\" -le 1 ]; then
        e2fsck -p \"$1\" > /dev/kmsg 2>&1
        rc=$?
    fi
    return \"$rc\"
}
"""
INIT_FSCK_OLD = """for dev in \"$rootdev\" \"$datadev\"; do
    e2fsck -p \"$dev\" > /dev/kmsg 2>&1
    rc=$?
    [ \"$rc\" -le 1 ] || rescue \"filesystem check failed ($rc) on $dev\"
done
"""
INIT_FSCK_NEW = """for dev in \"$rootdev\" \"$datadev\"; do
    y2_fsck_repair \"$dev\"
    rc=$?
    [ \"$rc\" -le 1 ] || rescue \"filesystem check failed ($rc) on $dev\"
done
"""
INIT_PREFLIGHT_DATA_OLD = "mount -t ext4 -o ro,noload \"$datadev\" /newdata || rescue 'update data preflight mount'\n"
INIT_PREFLIGHT_DATA_NEW = """mount -t ext4 -o ro,noload \"$datadev\" /newdata || {
    y2_fsck_repair \"$datadev\"
    [ \"$?\" -le 1 ] || rescue 'update data filesystem repair failed'
    mount -t ext4 -o ro,noload \"$datadev\" /newdata
} || rescue 'update data preflight mount'
"""
INIT_PREFLIGHT_ROOT_OLD = "mount -t ext4 -o ro,noload \"$rootdev\" /newroot || rescue 'root read-only mount failed'\n"
INIT_PREFLIGHT_ROOT_NEW = """mount -t ext4 -o ro,noload \"$rootdev\" /newroot || {
    y2_fsck_repair \"$rootdev\"
    [ \"$?\" -le 1 ] || rescue 'root filesystem repair failed'
    mount -t ext4 -o ro,noload \"$rootdev\" /newroot
} || rescue 'root read-only mount failed'
"""
INIT_PREFLIGHT_DATA2_OLD = "mount -t ext4 -o ro,noload \"$datadev\" /newdata || rescue 'data read-only mount failed'\n"
INIT_PREFLIGHT_DATA2_NEW = """mount -t ext4 -o ro,noload \"$datadev\" /newdata || {
    y2_fsck_repair \"$datadev\"
    [ \"$?\" -le 1 ] || rescue 'data filesystem repair failed'
    mount -t ext4 -o ro,noload \"$datadev\" /newdata
} || rescue 'data read-only mount failed'
"""
# The initramfs /init names a short rescue code (b1, s1, s2, s3, u1) before
# the reason text since Y2Linux 9.3.72. Keep the code-carrying forms beside
# the older ones so the same transform checks and patches both layouts.
INIT_FSCK_OLD_V2 = """for dev in "$rootdev" "$datadev"; do
    e2fsck -p "$dev" > /dev/kmsg 2>&1
    rc=$?
    if [ "$dev" = "$rootdev" ]; then part=s3; else part=s2; fi
    [ "$rc" -le 1 ] || rescue "$part" "filesystem check failed ($rc) on $dev"
done
"""
INIT_FSCK_NEW_V2 = """for dev in "$rootdev" "$datadev"; do
    if [ "$dev" = "$rootdev" ]; then part=s3; else part=s2; fi
    y2_fsck_repair "$dev"
    rc=$?
    [ "$rc" -le 1 ] || rescue "$part" "filesystem check failed ($rc) on $dev"
done
"""
INIT_PREFLIGHT_DATA_OLD_V2 = "mount -t ext4 -o ro,noload \"$datadev\" /newdata || rescue s2 'update data preflight mount'\n"
INIT_PREFLIGHT_DATA_NEW_V2 = """mount -t ext4 -o ro,noload "$datadev" /newdata || {
    y2_fsck_repair "$datadev"
    [ "$?" -le 1 ] || rescue s2 'update data filesystem repair failed'
    mount -t ext4 -o ro,noload "$datadev" /newdata
} || rescue s2 'update data preflight mount'
"""
INIT_PREFLIGHT_ROOT_OLD_V2 = "mount -t ext4 -o ro,noload \"$rootdev\" /newroot || rescue s3 'root read-only mount failed'\n"
INIT_PREFLIGHT_ROOT_NEW_V2 = """mount -t ext4 -o ro,noload "$rootdev" /newroot || {
    y2_fsck_repair "$rootdev"
    [ "$?" -le 1 ] || rescue s3 'root filesystem repair failed'
    mount -t ext4 -o ro,noload "$rootdev" /newroot
} || rescue s3 'root read-only mount failed'
"""
INIT_PREFLIGHT_DATA2_OLD_V2 = "mount -t ext4 -o ro,noload \"$datadev\" /newdata || rescue s2 'data read-only mount failed'\n"
INIT_PREFLIGHT_DATA2_NEW_V2 = """mount -t ext4 -o ro,noload "$datadev" /newdata || {
    y2_fsck_repair "$datadev"
    [ "$?" -le 1 ] || rescue s2 'data filesystem repair failed'
    mount -t ext4 -o ro,noload "$datadev" /newdata
} || rescue s2 'data read-only mount failed'
"""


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
        hdr = struct.unpack_from(">10I", kernel, at)
        magic, total, off_st, off_str, _rsv, ver, last, _cpu, size_str, size_st = hdr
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


def set_initrd_end(kernel: bytes, ramdisk_len: int) -> bytes:
    """Return kernel with /chosen/linux,initrd-end set to 0x84000000+length."""
    target = INITRD_BASE + ramdisk_len
    if not 0 <= target <= 0xFFFFFFFF:
        raise ValueError("initrd end outside 32 bits")
    value, offset = fdt_initrd_end(kernel)
    if value == target:
        return kernel
    out = bytearray(kernel)
    struct.pack_into(">I", out, offset, target)
    if fdt_initrd_end(bytes(out))[0] != target:
        raise ValueError("initrd-end did not land in the appended FDT")
    return bytes(out)


def patch_init(data: bytes) -> bytes:
    """The Iridium initramfs init: upstream boot/staging plus filesystem
    self-heal around read-only preflight and the fsck pass."""
    script = data.decode("utf-8")
    if INIT_HELPER_ANCHOR not in script:
        raise ValueError("initramfs init has no Iridium self-heal anchor")
    if "y2_fsck_repair()" not in script:
        script = script.replace(INIT_HELPER_ANCHOR, INIT_HELPER + INIT_HELPER_ANCHOR, 1)
    steps = (
        (((INIT_FSCK_OLD, INIT_FSCK_OLD_V2), (INIT_FSCK_NEW, INIT_FSCK_NEW_V2)), "fsck loop"),
        (((INIT_PREFLIGHT_DATA_OLD, INIT_PREFLIGHT_DATA_OLD_V2),
          (INIT_PREFLIGHT_DATA_NEW, INIT_PREFLIGHT_DATA_NEW_V2)), "data preflight mount"),
        (((INIT_PREFLIGHT_ROOT_OLD, INIT_PREFLIGHT_ROOT_OLD_V2),
          (INIT_PREFLIGHT_ROOT_NEW, INIT_PREFLIGHT_ROOT_NEW_V2)), "root preflight mount"),
        (((INIT_PREFLIGHT_DATA2_OLD, INIT_PREFLIGHT_DATA2_OLD_V2),
          (INIT_PREFLIGHT_DATA2_NEW, INIT_PREFLIGHT_DATA2_NEW_V2)), "data read-only mount"),
    )
    for (olds, news), label in steps:
        if any(new in script for new in news):
            continue
        for old, new in zip(olds, news):
            if old in script:
                script = script.replace(old, new, 1)
                break
        else:
            raise ValueError(f"initramfs init has no {label} to self-heal")
    if script.count("y2_fsck_repair") < 5:
        raise ValueError("initramfs init self-heal patch is incomplete")
    return script.encode("utf-8")


def _tool(name: str, rel: str):
    """Load one of Y2Linux's own Python tools (the boot image writer, the
    update packager) by path."""
    spec = importlib.util.spec_from_file_location(name, UPDATE_TOOLS / rel)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def dump(obj: dict) -> bytes:
    """JSON as these files are written: two-space indent, final newline."""
    return (json.dumps(obj, indent=2) + "\n").encode()


def sequence(upstream: int, revision: int) -> int:
    """Iridium's release sequence: the Y2Linux release's base plus revision.

    When re-packaging an existing Iridium release whose update_sequence is
    already base + old_revision, round down to the 100-step Y2Linux base.
    """
    base = (upstream // 100) * 100
    if not 1 <= revision <= 99 or base <= 0:
        raise ValueError("revision must be 1-99 on a positive Y2Linux sequence base")
    return base + revision


def trust(base: dict) -> dict:
    """The Y2Linux trust list with Iridium's release key added."""
    keys = [k for k in base["keys"] if k.get("id") != KEY_ID]
    keys.append({
        "id": KEY_ID,
        "purpose": "release",
        "status": "active",
        "public_key_hex": PUBLIC_KEY_FILE.read_text().strip(),
        "minimum_sequence": 1,
        "maximum_sequence": 2147483647,
        "allow_downgrade": False,
    })
    return dict(base, keys=keys)


def channel() -> dict:
    """The channel file: Iridium's releases."""
    return {"schema": 1, "name": "iridium", "manifest_url": CHANNEL_URL,
            "allowed_redirect_hosts": REDIRECT_HOSTS}


def debugfs_cat(image: Path, path: str) -> bytes:
    """A file's bytes from an ext4 image."""
    r = subprocess.run(["debugfs", "-R", f'cat "/{path}"', str(image)], capture_output=True)
    if r.returncode or not r.stdout:
        raise RuntimeError(f"{path} is not in {image}")
    return r.stdout


def apply_root(image: Path, seq: int, version: str) -> dict:
    """Write the channel, trust list, sequence and version into the system
    image; returns the image's new versions.json (what the package is
    signed with)."""
    versions = json.loads(debugfs_cat(image, VERSIONS))
    upstream = versions.get("upstream_release_version", versions["release_version"])
    versions.update(release_version=version, update_sequence=seq,
                    upstream_release_version=upstream)
    compat = json.loads(debugfs_cat(image, COMPAT))
    compat["sequence"] = seq
    files = {
        CHANNEL: dump(channel()),
        TRUST: dump(trust(json.loads(debugfs_cat(image, TRUST)))),
        COMPAT: json.dumps(compat, separators=(",", ":")).encode(),
        VERSIONS: dump(versions),
    }
    with tempfile.TemporaryDirectory() as tmp:
        cmds = []
        for i, (path, data) in enumerate(files.items()):
            src = Path(tmp) / str(i)
            src.write_bytes(data)
            cmds += [f'rm "/{path}"', f'write "{src}" "/{path}"', f'sif "/{path}" mode 0100644',
                     f'sif "/{path}" uid 0', f'sif "/{path}" gid 0']
        r = subprocess.run(["debugfs", "-w", "-f", "/dev/stdin", str(image)],
                           input="\n".join(cmds) + "\n", capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(r.stderr)
    for path, data in files.items():
        if debugfs_cat(image, path) != data:
            raise RuntimeError(f"{path} did not land in {image}")
    return versions


def _cpio_replace(cpio: bytes, files: dict[str, bytes]) -> bytes:
    """A newc cpio archive with the named members' contents replaced (and
    nothing else changed). Every name must be found."""
    out, pos, left = bytearray(), 0, set(files)
    while True:
        head = cpio[pos:pos + 110]
        if head[:6] != b"070701":
            raise ValueError("not a newc cpio archive")
        fields = [int(head[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        size, namesize = fields[6], fields[11]
        name_end = pos + 110 + namesize
        name = cpio[pos + 110:name_end - 1].decode()
        data_at = (name_end + 3) & ~3
        data_end = (data_at + size + 3) & ~3
        if name in files:
            data = files[name]
            fields[6] = len(data)
            out += b"070701" + b"".join(b"%08X" % f for f in fields)
            out += cpio[pos + 110:data_at] + data + bytes(-len(data) % 4)
            left.discard(name)
        else:
            out += cpio[pos:data_end]
        pos = data_end
        if name == "TRAILER!!!":
            out += cpio[pos:]
            break
    if left:
        raise ValueError("not in the initramfs: " + ", ".join(sorted(left)))
    return bytes(out)


def _boot_parts(image: bytes):
    """Kernel and gzip ramdisk of a legacy MTK boot image (without their
    512-byte wrappers), and whether it is the recovery image."""
    ks, _, rs, _, _, _, _, page = struct.unpack("<8I", image[8:40])
    kernel = image[page + 512:page + ks]
    off = page + -(-ks // page) * page
    ramdisk = image[off:off + rs]
    return kernel, ramdisk[512:], ramdisk[8:16] == b"RECOVERY"


def _mtk_wrap(tag: bytes, payload: bytes) -> bytes:
    """Build the 512-byte MTK legacy wrapper header followed by payload."""
    return (b"\x88\x16\x88\x58" + struct.pack("<I", len(payload)) +
            tag.ljust(32, b"\x00") + b"\xff" * 472 + payload)


def _pack_boot_from_template(template: bytes, kernel: bytes, ramdisk: bytes, recovery: bool) -> bytes:
    """Rebuild an MTK Android boot/recovery image preserving template header fields."""
    page = struct.unpack("<I", template[36:40])[0]
    ks_old, _, rs_old = struct.unpack("<3I", template[8:20])
    old_end = page + (-(-ks_old // page) * page) + (-(-rs_old // page) * page)
    tail = template[old_end:]
    kw = _mtk_wrap(b"KERNEL", kernel)
    rw = _mtk_wrap(b"RECOVERY" if recovery else b"ROOTFS", ramdisk)
    hdr = bytearray(template[:page])
    struct.pack_into("<I", hdr, 8, len(kw))
    struct.pack_into("<I", hdr, 16, len(rw))
    import hashlib
    h = hashlib.sha1()
    for p in (kw, rw, b""):
        h.update(p)
        h.update(struct.pack("<I", len(p)))
    hdr[576:608] = h.digest().ljust(32, b"\x00")
    pad = lambda b: b + bytes(-len(b) % page)
    return bytes(hdr) + pad(kw) + pad(rw) + tail


def patch_boot(path: Path, seq: int, limit: int, splash: bytes | None = None) -> None:
    """Put Iridium's trust list and sequence into the initramfs of a BOOTIMG
    or RECOVERY image, rebuilt with Y2Linux's image writer or the built-in
    template packer. limit: the partition's size. splash: the boot screen
    program to put in place of the platform's (a package with one iPod shows
    the iPod's own start-up screen from the first frame); None keeps the
    platform's program with Iridium's wordmark."""
    image = path.read_bytes()
    if (UPDATE_TOOLS / "build/bootimage.py").is_file():
        y2_pack = _tool("y2_bootimage", "build/bootimage.py").pack
        pack = lambda k, r, rec: y2_pack(k, r, rec)
    else:
        pack = lambda k, r, rec: _pack_boot_from_template(image, k, r, rec)
    kernel, ramdisk, recovery = _boot_parts(image)
    if pack(kernel, ramdisk, recovery) != image:
        raise RuntimeError(f"{path.name}: the image writer does not reproduce it; not changing it")
    cpio = gzip.decompress(ramdisk)
    names = {}
    pos = 0
    while True:                     # the current trust and compat files
        f = [int(cpio[pos + 6 + 8 * i:pos + 14 + 8 * i], 16) for i in range(13)]
        name_end = pos + 110 + f[11]
        name = cpio[pos + 110:name_end - 1].decode()
        data_at = (name_end + 3) & ~3
        if name in ("init", TRUST, COMPAT, "sbin/reborn-splash", "sbin/y2-offline-charge"):
            names[name] = cpio[data_at:data_at + f[6]]
        pos = (data_at + f[6] + 3) & ~3
        if name == "TRAILER!!!":
            break
    compat = json.loads(names[COMPAT])
    compat["sequence"] = seq
    replacements = {
        "init": patch_init(names["init"]),
        TRUST: dump(trust(json.loads(names[TRUST]))),
        COMPAT: json.dumps(compat, separators=(",", ":")).encode(),
    }
    if "sbin/reborn-splash" in names:
        if splash is None:
            sys.path.insert(0, str(HERE / "poc"))
            import patch_reborn_splash
            splash = patch_reborn_splash.patch_bytes(names["sbin/reborn-splash"])
        replacements["sbin/reborn-splash"] = splash
    charger = HERE / "poc" / "iridium-offline-charge"
    if "sbin/y2-offline-charge" in names and charger.is_file():
        replacements["sbin/y2-offline-charge"] = charger.read_bytes()
    new = _cpio_replace(cpio, replacements)
    new_ramdisk = gzip.compress(new, 9, mtime=0)
    old_end, _ = fdt_initrd_end(kernel)
    old_target = INITRD_BASE + len(ramdisk)
    if old_end != old_target:
        raise RuntimeError(f"{path.name}: kernel initrd-end {old_end:#x} does not match "
                           f"the source ramdisk ({old_target:#x})")
    kernel2 = set_initrd_end(kernel, len(new_ramdisk))
    out = pack(kernel2, new_ramdisk, recovery)
    if len(out) > limit:
        raise RuntimeError(f"{path.name}: {len(out)} bytes do not fit its {limit}-byte partition")
    k2, r2, rec2 = _boot_parts(out)
    if k2 != kernel2 or rec2 != recovery or gzip.decompress(r2) != new:
        raise RuntimeError(f"{path.name}: the rebuilt image does not read back")
    if fdt_initrd_end(k2)[0] != INITRD_BASE + len(r2):
        raise RuntimeError(f"{path.name}: rebuilt image initrd-end does not match its ramdisk")
    path.write_bytes(out)


def package(folder: Path, versions: dict, out: Path, private: Path, notes: str = "") -> dict:
    """Sign the over-the-air package of a built first-flash folder with
    Y2Linux's own packager: the same system, boot and recovery images."""
    pkg = _tool("y2_update_package", "update/package.py")
    rec = folder / "RECOVERY.img"
    return pkg.build(folder / "Y2ROOT.img", versions, out, private, KEY_ID,
                     versions["update_sequence"], bootimg=folder / "BOOTIMG.img",
                     recovery=rec, notes=notes)
