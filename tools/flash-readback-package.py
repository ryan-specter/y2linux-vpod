#!/usr/bin/env python3
"""Flash this readback package with MTKClient (Linux/macOS).

    python3 flash-mtkclient.py /path/to/mtkclient [--keep-data] [--check-only] [--yes]

Run it, then connect the switched-off Y2 by USB. By default it writes the
package's primary partition set at native EMMC_USER offsets. With --keep-data
it writes only the preserve-data set (BOOTIMG and ANDROID). Files and target
offsets come from manifest.json and are checked against SHA256SUMS first.

Before anything is written, the first 4 KiB of every target are read and
checked: Android boot magic for boot images, the ext4 volume label for ext4
images, and the first 512 bytes for raw images. A wrong offset, or a player
with a different layout, stops it with nothing written. Writes larger than
50 MiB are split into 50 MiB DA commands. After each write, the first 4 MiB
are read back and compared.
"""
import hashlib
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
CHECK = 0x1000                  # bytes read from each target before writing
VERIFY = 4 << 20                # bytes read back after each write
SEGMENT = 50 << 20              # bytes per DA write command, as Updater CE uses
ALLOWED_FLAGS = {"--keep-data", "--check-only", "--yes"}


def sha256_file(path: Path) -> str:
    """Return the SHA-256 hex digest of one file, read in chunks."""
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        while True:
            block = handle.read(1 << 20)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()


def ext4_label(head: bytes):
    """Return the raw ext4 volume label, or None when head has no ext4 superblock."""
    if len(head) < 2048:
        return None
    sb = head[1024:2048]
    if sb[0x38:0x3A] != b"\x53\xef":
        return None
    return sb[0x78:0x88].rstrip(b"\0")


def file_ext4_label(path: Path):
    """Read the ext4 label from the first 4 KiB of an image file."""
    with path.open("rb") as handle:
        return ext4_label(handle.read(CHECK))


def main() -> int:
    """Preflight every target, confirm, write each image and verify its first 4 MiB."""
    args = sys.argv[1:]
    flags = {arg for arg in args if arg.startswith("--")}
    unknown = flags - ALLOWED_FLAGS
    positional = [arg for arg in args if not arg.startswith("--")]
    if unknown or len(positional) != 1:
        print(__doc__)
        return 2

    keep = "--keep-data" in flags
    check_only = "--check-only" in flags
    mtkclient_dir = Path(positional[0]).expanduser().resolve()
    if not mtkclient_dir.is_dir():
        print(f"mtkclient directory not found: {mtkclient_dir}")
        return 2

    manifest_path = HERE / "manifest.json"
    sums_path = HERE / "SHA256SUMS"
    if not manifest_path.is_file() or not sums_path.is_file():
        print("manifest.json or SHA256SUMS is missing: run from the package folder")
        return 1
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("schema") != "org.y2linux.readback-package/v1":
        print(f"unsupported manifest schema: {manifest.get('schema')!r}: stopping")
        return 1
    profile_key = "download_preserve" if keep else "download_primary"
    rows = [part for part in manifest.get("partitions", []) if part.get(profile_key)]
    if not rows:
        print(f"manifest has no partitions for {profile_key}: stopping")
        return 1
    required = {
        "name", "file", "partition_size_bytes", "size_bytes",
        "image_size_bytes", "native_user_start_bytes", "check_kind", "protected",
    }
    for part in rows:
        missing = required - set(part)
        if missing:
            print(f"manifest entry {part.get('name', '?')} lacks {sorted(missing)}: stopping")
            return 1
        if part["image_size_bytes"] != part["size_bytes"]:
            print(f"{part['name']}: image_size_bytes differs from size_bytes: stopping")
            return 1
        if part["native_user_start_bytes"] is None:
            print(f"{part['name']}: no native user offset: stopping")
            return 1
        if part["check_kind"] not in ("boot", "ext4", "raw"):
            print(f"{part['name']}: unsupported check_kind {part['check_kind']!r}: stopping")
            return 1

    protected = set(manifest.get("protected_partitions", []))
    bad = [part["name"] for part in rows if part["name"] in protected or part.get("protected")]
    if bad:
        print(f"refusing protected partitions in download set: {', '.join(bad)}")
        return 1

    sums = {}
    for line in sums_path.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        digest, rel = line.split("  ", 1)
        sums[rel] = digest

    print(f"profile: {'preserve-data' if keep else 'primary'} "
          f"({', '.join(part['name'] for part in rows)})")
    for part in rows:
        image = HERE / part["file"]
        if not image.is_file():
            print(f"{part['name']}: missing image {part['file']}: stopping")
            return 1
        if part["size_bytes"] != part["partition_size_bytes"]:
            print(f"{part['name']}: image size {part['size_bytes']} does not fill "
                  f"partition {part['partition_size_bytes']}: stopping")
            return 1
        if image.stat().st_size != part["size_bytes"]:
            print(f"{part['name']}: {part['file']} is {image.stat().st_size} bytes, "
                  f"expected {part['size_bytes']}: stopping")
            return 1
        digest = sha256_file(image)
        if sums.get(part["file"]) != digest or digest != part["sha256"]:
            print(f"{part['name']}: SHA-256 mismatch for {part['file']}: stopping")
            return 1
    print("checksums: ok")

    import logging

    sys.path.insert(0, str(mtkclient_dir))
    from mtkclient.Library.DA.mtk_da_handler import DaHandler
    from mtkclient.Library.mtk_class import Mtk
    from mtkclient.config.mtk_config import MtkConfig

    config = MtkConfig(loglevel=logging.INFO, gui=None, guiprogress=None)
    mtk = Mtk(config=config, loglevel=logging.INFO)
    da = DaHandler(mtk, logging.INFO)
    print("waiting for the Y2: connect it switched off")
    mtk = da.connect(mtk, ".")
    if mtk is None:
        print("no connection")
        return 1
    mtk = da.configure_da(mtk)

    tmp = HERE / ".readback"

    def read(off: int, count: int) -> bytes:
        """Read count bytes at off. The DA reads whole 1 MiB packets; use a temp file."""
        whole = max(0x100000, (count + 0xFFFFF) & ~0xFFFFF)
        ok = mtk.daloader.readflash(
            addr=off, length=whole, filename=str(tmp), parttype="user", display=False
        )
        data = tmp.read_bytes()[:count] if ok and tmp.exists() else b""
        tmp.unlink(missing_ok=True)
        return data

    for part in rows:
        name = part["name"]
        image = HERE / part["file"]
        off = part["native_user_start_bytes"]
        kind = part["check_kind"]
        head = read(off, CHECK)
        if len(head) < CHECK:
            print(f"{name}: cannot read native address {hex(off)}: stopping, nothing written")
            return 1
        if kind == "boot":
            with image.open("rb") as handle:
                want_head = handle.read(512)
            ok = head[:8] == b"ANDROID!" and want_head[:8] == b"ANDROID!"
            what = "an Android boot image"
        elif kind == "ext4":
            want = file_ext4_label(image)
            got = ext4_label(head)
            ok = want is not None and got == want
            what = f"ext4 labelled {want!r} (found {got!r})"
        else:
            with image.open("rb") as handle:
                want_head = handle.read(512)
            ok = head[:512] == want_head
            what = "the image's first 512 bytes"
        print(f"{name} at {hex(off)} native: {'ok' if ok else 'NOT'} {what}")
        if not ok:
            # The legacy scatter linear address is native + 0x880000. Show what
            # lies there so a DA that counts addresses the other way is clear.
            alt_off = off + 0x880000
            alt = read(alt_off, CHECK)
            print(f"  at legacy linear {hex(alt_off)}: starts {alt[:16].hex()}")
            print("stopping, nothing written")
            return 1
    if check_only:
        print("check only: nothing written")
        return 0

    total = sum(part["size_bytes"] for part in rows)
    if "--yes" not in flags:
        try:
            answer = input(
                f"Write {len(rows)} partitions ({total} bytes) to this Y2? "
                "Type YES to continue: "
            )
        except EOFError:
            answer = ""
        if answer.strip().upper() != "YES":
            print("cancelled, nothing written")
            return 1

    for part in rows:
        name = part["name"]
        image = HERE / part["file"]
        off = part["native_user_start_bytes"]
        size = part["size_bytes"]
        print(f"writing {part['file']} to {name} ({hex(off)} native, {size} bytes)", flush=True)
        written = 0
        segment = 0
        segments = max(1, (size + SEGMENT - 1) // SEGMENT)
        while written < size:
            chunk = min(SEGMENT, size - written)
            segment += 1
            if segments > 1:
                print(f"  segment {segment}/{segments}: native {hex(off + written)}, "
                      f"file offset {hex(written)}, {chunk >> 20} MiB", flush=True)
            ok = mtk.daloader.writeflash(
                addr=off + written,
                length=chunk,
                filename=str(image),
                offset=written,
                parttype="user",
            )
            if not ok:
                print(f"{name}: write failed at native {hex(off + written)}")
                return 1
            written += chunk
        back = read(off, min(VERIFY, size))
        with image.open("rb") as handle:
            expected = handle.read(min(VERIFY, size))
        if back != expected:
            print(f"{name}: read-back differs")
            return 1
        print(f"{name}: written and first {len(back)} bytes verified")
    print("done: unplug the Y2 and press Power")
    return 0


if __name__ == "__main__":
    sys.exit(main())
