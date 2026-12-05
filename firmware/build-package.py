#!/usr/bin/env python3
"""Build an owner-personalised Y2 Linux first-install package.

The package is a folder containing four partition images, a scatter file for
SP Flash Tool, a script for MTKClient, a manifest and SHA-256 sums. It writes
only BOOTIMG, RECOVERY, ANDROID and USRDATA.

The only thing that makes the package personal is the SSH public key written
into the data image; everything else is byte-identical to the released images.
The key gives this computer root access over the player's USB network.

Usage:
    python3 firmware/build-package.py --release <release zip or folder> \
        --output firmware/out/y2-ssh [--stock-system <system.img>]

Exit status is 0 only when every verification passed.
"""
from __future__ import annotations

import argparse
import atexit
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

import boot_image_check

# Partition coordinates we are allowed to write. These are properties of the
# board's stock partition table, not of any particular release; a scatter file
# that disagrees with them is rejected rather than trusted.
EXPECTED = {
    "BOOTIMG": {"start": 0x1D80000, "size": 0x1000000, "file": "BOOTIMG.img"},
    "RECOVERY": {"start": 0x2D80000, "size": 0x1000000, "file": "RECOVERY.img"},
    "ANDROID": {"start": 0x5180000, "size": 0x33400000, "file": "Y2ROOT.img"},
    "USRDATA": {"start": 0x40380000, "size": 0x32000000, "file": "Y2DATA.img"},
}

# Rows that must never be selected in a scatter file we hand to a user. They
# carry the bootloaders, calibration and identity of the specific player.
FORBIDDEN = {
    "PRELOADER", "MBR", "EBR1", "PRO_INFO", "NVRAM", "PROTECT_F", "PROTECT_S",
    "SECCFG", "UBOOT", "SEC_RO", "MISC", "LOGO", "EBR2", "EXPDB", "CACHE",
    "FAT", "BMTPOOL",
}

DATA_LABEL = "Y2DATA"
DATA_UUID = "79324c69-6e75-4801-8000-000000000102"
KEY_PATH_IN_IMAGE = "/ssh/authorized_keys.d/authorized_keys"


def log(message: str) -> None:
    """Print one progress line to stderr, keeping stdout for the JSON result."""
    print(message, file=sys.stderr, flush=True)


def fail(message: str) -> "NoReturn":
    """Abort with a human-readable reason; no partial output is published."""
    raise SystemExit(f"error: {message}")


def sha256(path: Path) -> str:
    """Return the SHA-256 of a regular file, streaming so large images are fine."""
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def run(argv: list[str], **kwargs) -> subprocess.CompletedProcess:
    """Run a command with captured output and report its stderr on failure."""
    result = subprocess.run(argv, capture_output=True, text=True, **kwargs)
    if result.returncode != 0:
        fail(f"{argv[0]} failed ({result.returncode}): {result.stderr.strip()}")
    return result


def locate_release(source: Path) -> Path:
    """Return a folder holding the release images, unpacking a zip if needed.

    The release archive wraps its files in one top-level directory. We accept
    either an unpacked folder or the zip itself so the builder is usable both
    from a cache and from a fresh download.
    """
    if source.is_dir():
        candidates = [source] + [p for p in source.iterdir() if p.is_dir()]
        for candidate in candidates:
            if (candidate / "manifest.json").is_file() and (candidate / "BOOTIMG.img").is_file():
                return candidate
        fail(f"no release images found under {source}")

    if source.is_file() and zipfile.is_zipfile(source):
        target = source.parent / (source.stem + "-unpacked")
        if not target.is_dir():
            log(f"unpacking {source.name}")
            with zipfile.ZipFile(source) as archive:
                archive.extractall(target)
        return locate_release(target)

    fail(f"not a release folder or zip: {source}")


def load_manifest(release: Path) -> dict:
    """Read the release manifest and check the fields the package depends on."""
    manifest = json.loads((release / "manifest.json").read_text())
    # The schema id is the release format's own identifier, not a choice of ours.
    if manifest.get("schema") != "org.schulzcode.y2linux.release/v1":
        fail("unexpected release manifest schema")
    if manifest.get("layout_version") != 1:
        fail("unsupported partition layout version")
    hardware = manifest.get("hardware_compatibility", {})
    if hardware.get("board") != "Y2 eastaeon82_wet_kk":
        fail(f"release targets {hardware.get('board')!r}, not this board")
    return manifest


def release_checksums(release: Path) -> dict[str, str]:
    """Parse the release's SHA256SUMS into a name-to-digest map.

    Used for files that ship in the release folder without being listed in the
    release manifest, such as the recovery image.
    """
    path = release / "SHA256SUMS"
    if not path.is_file():
        fail("release has no SHA256SUMS")
    sums: dict[str, str] = {}
    for line in path.read_text().splitlines():
        match = re.match(r"^([0-9a-f]{64})  (.+)$", line)
        if match:
            sums[match.group(2).strip()] = match.group(1)
    return sums


def verify_payloads(release: Path, manifest: dict) -> dict[str, Path]:
    """Verify every payload against the release manifest and return its path.

    Files declared in the manifest are checked against their declared size and
    digest. Files that ship beside it (the recovery image) are checked against
    the release's checksum list. Hashing ~1.4 GB takes a few seconds and is the
    difference between a package that boots and a support thread. It is always
    done.
    """
    found: dict[str, Path] = {}
    sums = release_checksums(release)
    for payload in manifest["payloads"]:
        partition = payload["target_partition"]
        if partition not in EXPECTED:
            fail(f"release contains unexpected payload {partition}")
        path = release / payload["raw"]["file"]
        if not path.is_file():
            fail(f"missing payload file {path.name}")
        size = path.stat().st_size
        if size != payload["raw"]["size_bytes"]:
            fail(f"{path.name}: size {size} != manifest {payload['raw']['size_bytes']}")
        log(f"verifying {path.name} ({size // (1 << 20)} MiB)")
        actual = sha256(path)
        if actual != payload["raw"]["sha256"]:
            fail(f"{path.name}: sha256 {actual} != manifest {payload['raw']['sha256']}")
        found[partition] = path

    for partition, spec in EXPECTED.items():
        if partition in found:
            continue
        path = release / spec["file"]
        if not path.is_file():
            fail(f"release does not provide {partition}")
        expected = sums.get(spec["file"])
        if not expected:
            fail(f"{spec['file']} is not covered by the release checksums")
        log(f"verifying {path.name} ({path.stat().st_size // (1 << 20)} MiB) against SHA256SUMS")
        actual = sha256(path)
        if actual != expected:
            fail(f"{path.name}: sha256 {actual} != SHA256SUMS {expected}")
        found[partition] = path
    return found


def parse_scatter(text: str) -> dict[str, dict]:
    """Parse an MTK scatter file into one record per partition row.

    Only the fields we validate are extracted; unknown fields are ignored so a
    newer scatter does not break the builder.
    """
    rows: dict[str, dict] = {}
    for block in re.split(r"(?m)^- partition_index: ", text)[1:]:
        def field(name: str) -> str:
            match = re.search(rf"^  {name}:\s*(\S+)", block, re.M)
            if not match:
                fail(f"scatter row without {name}")
            return match.group(1)

        rows[field("partition_name")] = {
            "start": int(field("physical_start_addr"), 16),
            "size": int(field("partition_size"), 16),
            "file": field("file_name"),
            "download": field("is_download").lower() == "true",
        }
    if len(rows) != 21:
        fail(f"scatter has {len(rows)} rows, expected the stock 21")
    return rows


def verify_scatter(path: Path) -> None:
    """Check that the scatter selects exactly our four partitions.

    This is the last line of defence before a user clicks Download: a stray
    `true` on PRELOADER or NVRAM is unrecoverable, so it is a hard failure.
    """
    rows = parse_scatter(path.read_text())
    for name in FORBIDDEN:
        if rows.get(name, {}).get("download"):
            fail(f"scatter selects forbidden partition {name}")
    for name, expected in EXPECTED.items():
        row = rows.get(name)
        if row is None:
            fail(f"scatter lacks {name}")
        if not row["download"]:
            fail(f"scatter does not select {name}")
        if row["file"] != expected["file"]:
            fail(f"scatter {name} points at {row['file']}, expected {expected['file']}")
        if row["start"] != expected["start"]:
            fail(f"scatter {name} starts at 0x{row['start']:x}, expected 0x{expected['start']:x}")
        if row["size"] != expected["size"]:
            fail(f"scatter {name} is 0x{row['size']:x} bytes, expected 0x{expected['size']:x}")
    log(f"scatter verified: {', '.join(EXPECTED)} only")


def verify_preserving_scatter(path: Path) -> None:
    """Check the update scatter touches only kernel and root filesystem."""
    rows = parse_scatter(path.read_text())
    for name, row in rows.items():
        if row["download"] and name not in ("BOOTIMG", "ANDROID"):
            fail(f"preserve-data scatter selects {name}")


def validate_public_key(text: str) -> str:
    """Return the key text if it is one well-formed OpenSSH public key line."""
    key = text.strip()
    if not key or "\n" in key:
        fail("public key must be exactly one line")
    if not re.match(r"^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp256)\s+AAAA[0-9A-Za-z+/]+=*\s*(.*)$", key):
        fail("public key is not an OpenSSH public key")
    return key + "\n"


def inject_key(image: Path, key_text: str) -> None:
    """Write the public key into the data image and make it root-only.

    The image already contains the directory skeleton; we add one file. The file
    mode 0600 and ownership 0:0 match what the SSH service expects for an
    authorized_keys entry and refuse any other account.
    """
    # Keep the temporary key beside the image: the system temp directory may be a
    # small in-memory filesystem while the image lives on a real disk.
    with tempfile.NamedTemporaryFile("w", delete=False, dir=image.parent, prefix="y2key-") as handle:
        handle.write(key_text)
        key_file = Path(handle.name).resolve()

    try:
        # debugfs resolves a leading "/" in its source argument as an image path,
        # so it is invoked from the image's directory with a bare file name.
        workdir = image.resolve().parent
        image_name = image.resolve().name

        def debugfs(writable: bool, command: str) -> subprocess.CompletedProcess:
            """Run one debugfs command against the image from its own directory."""
            argv = ["debugfs"] + (["-w"] if writable else []) + ["-R", command, image_name]
            return subprocess.run(argv, cwd=workdir, capture_output=True, text=True)

        # One debugfs session for every mutation. Opening the image several times
        # in a row lets a later session allocate blocks from a stale view and
        # corrupt the filesystem; a command file keeps it to a single open/close.
        commands: list[str] = []
        if "Inode:" not in debugfs(False, "stat /ssh/authorized_keys.d").stdout:
            commands.append("mkdir /ssh/authorized_keys.d")
        if "Inode:" in debugfs(False, f"stat {KEY_PATH_IN_IMAGE}").stdout:
            # debugfs will not overwrite a file, and a placeholder can exist after
            # an interrupted run. Its absence is the normal case.
            commands.append(f"rm {KEY_PATH_IN_IMAGE}")
        commands += [
            f"write {key_file.name} {KEY_PATH_IN_IMAGE}",
            f"sif {KEY_PATH_IN_IMAGE} mode 0100600",
            f"sif {KEY_PATH_IN_IMAGE} uid 0",
            f"sif {KEY_PATH_IN_IMAGE} gid 0",
        ]
        command_file = workdir / (image_name + ".commands")
        command_file.write_text("\n".join(commands) + "\n")
        try:
            run(["debugfs", "-w", "-f", str(command_file), image_name], cwd=workdir)
        finally:
            command_file.unlink(missing_ok=True)

        readback = debugfs(False, f"cat {KEY_PATH_IN_IMAGE}").stdout
        if readback != key_text:
            fail(f"public key read-back does not match what was written ({len(readback)} bytes read)")
        mode = debugfs(False, f"stat {KEY_PATH_IN_IMAGE}").stdout
        if "Mode:  0600" not in mode:
            fail("public key file is not mode 0600")
    finally:
        key_file.unlink(missing_ok=True)


def check_data_image(image: Path) -> None:
    """Confirm the filesystem label, UUID and health of the data image."""
    identity = run(["blkid", "-p", "-o", "export", str(image)]).stdout
    for field in (f"TYPE=ext4", f"LABEL={DATA_LABEL}", f"UUID={DATA_UUID}"):
        if field + "\n" not in identity:
            fail(f"data image lacks {field}")
    result = subprocess.run(["e2fsck", "-f", "-n", str(image)], capture_output=True, text=True)
    if result.returncode != 0:
        fail(f"data image filesystem has errors: {result.stdout.strip()[-400:]}")


def check_stock_system(path: Path) -> dict:
    """Verify an owner-supplied stock system image and describe it.

    The image supplies the radio firmware the player installs on itself. We do
    not inspect its contents here beyond identity; the platform verifies each
    radio file before using it.
    """
    if not path.is_file():
        fail(f"stock system image not found: {path}")
    size = path.stat().st_size
    if size < 700 << 20:
        fail(f"stock system image looks too small ({size} bytes)")
    digest = sha256(path)
    log(f"stock system image {size // (1 << 20)} MiB sha256 {digest}")
    return {"file": "stock/system.img", "bytes": size, "sha256": digest}


def write_readme(output: Path, manifest: dict, has_stock: bool) -> None:
    """Write the operator-facing instructions shipped inside the package."""
    version = manifest["release_version"]
    stock_note = (
        "\nThe folder `stock/` holds the stock system image. It is required once per\n"
        "player for the Wi-Fi/Bluetooth/FM radio firmware and is also the way back to\n"
        "the stock system. Keep it.\n"
        if has_stock else
        "\nNo stock system image is included. Wi-Fi, Bluetooth and FM stay off until\n"
        "one is installed: copy the official stock `system.img` to the player's\n"
        "`Firmware` folder over USB, or run `tools/y2 radio <system.img>`.\n"
    )
    (output / "README.md").write_text(f"""# Y2 Linux first install ({version}) with SSH

This folder writes four partitions and nothing else: **BOOTIMG, RECOVERY,
ANDROID, USRDATA**. The bootloaders, calibration, NVRAM and protected partitions
are never touched.

The data image carries the SSH public key of the computer that built this
package. After the first boot, that computer can log in as root over the USB
cable.

## With SP Flash Tool

1. Open SP Flash Tool, tab **Download**, mode **Download Only**.
2. Load `MT6582_Android_scatter.txt` from this folder.
3. Check that exactly these rows are ticked and point at these files:

   | Row | File |
   | --- | --- |
   | BOOTIMG | BOOTIMG.img |
   | RECOVERY | RECOVERY.img |
   | ANDROID | Y2ROOT.img |
   | USRDATA | Y2DATA.img |

4. Click **Download**, then connect the switched-off player.
5. Wait for the green tick, unplug, press Power.

## With MTKClient (Linux)

```sh
./flash-mtkclient.sh
```

It asks for confirmation, then writes the four native ranges; connect the
player when prompted. Requires `mtkclient` in the current Python environment.

## After the first boot

1. Let the player finish "Setting up storage", then restart it once.
2. Run `tools/y2 net up && tools/y2 wait` on the build computer.
3. `tools/y2 ssh` opens a root shell.

## Updates

Reinstall later with `MT6582_preserve_data_scatter.txt`: it selects BOOTIMG and
ANDROID only and keeps settings, library and radio firmware.

## Going back to stock

Load the stock scatter file, select only BOOTIMG (`boot.img`), RECOVERY
(`recovery.img`), ANDROID (`system.img`) and USRDATA (`userdata.img`). Never tick
PRELOADER or UBOOT.
{stock_note}
## Integrity

```sh
sha256sum -c SHA256SUMS
```
""")


def write_mtk_script(output: Path) -> None:
    """Write the MTKClient flashing wrapper for Linux hosts."""
    script = output / "flash-mtkclient.sh"
    script.write_text("""#!/usr/bin/env bash
# Flash this package with MTKClient.
#
# MTKClient talks to the boot ROM directly, so the player must be switched off
# and connected only when prompted. Only the four partitions below are written.
set -euo pipefail
cd "$(dirname "$0")"

MTK="${MTK:-mtk}"                      # override with MTK=/path/to/mtk

command -v "$MTK" >/dev/null || {
    echo "mtkclient not found. Install it, or set MTK=/path/to/mtk." >&2
    exit 1
}

sha256sum -c SHA256SUMS >/dev/null

# The scatter addresses are relative to the partition table at 0xB80000 in
# EMMC_USER. MTKClient's raw DA path addresses the user area directly and this
# board exposes no readable GPT, so write the four native ranges below. The
# base is 0xB80000 (23552 sectors); using partition names here fails because
# MTKClient cannot detect the table.
write_raw() {
    local offset="$1" file="$2" length
    length=$(stat -c%s "$file")
    echo "  $file -> $offset ($length bytes)"
    "$MTK" wo "$offset" "$length" "$file"
}

echo "This will write:"
echo "  BOOTIMG.img  at 0x2900000   (Linux kernel + initramfs)"
echo "  RECOVERY.img at 0x3900000   (update/rollback image)"
echo "  Y2ROOT.img   at 0x5d00000   (root filesystem)"
echo "  Y2DATA.img   at 0x40f00000  (data, carries the SSH key)"
echo
read -r -p "Type FLASH to continue: " answer
[ "$answer" = FLASH ] || { echo "cancelled"; exit 1; }

# BROM handshake happens here; connect the player only after this line prints.
echo "Connect the switched-off player now."
write_raw 0x2900000 BOOTIMG.img
write_raw 0x3900000 RECOVERY.img
write_raw 0x5d00000 Y2ROOT.img
write_raw 0x40f00000 Y2DATA.img
echo "Done. Unplug, then press Power."
""")
    script.chmod(0o755)


def build_manifest(output: Path, manifest: dict, files: dict[str, Path], stock: dict | None) -> None:
    """Write our package manifest: what is inside and exactly what gets written."""
    payloads = []
    for name, spec in EXPECTED.items():
        path = output / spec["file"]
        payloads.append({
            "partition": name,
            "file": spec["file"],
            "absolute_start_bytes": spec["start"],
            "maximum_size_bytes": spec["size"],
            "bytes": path.stat().st_size,
            "sha256": sha256(path),
        })
    document = {
        "schema": "org.y2.package/v1",
        "kind": "first-install-personalised",
        "release_version": manifest["release_version"],
        "kernel_version": manifest.get("kernel_version"),
        "layout_version": manifest["layout_version"],
        "writes_partitions": list(EXPECTED),
        "never_writes": sorted(FORBIDDEN),
        "payloads": payloads,
        "stock_system": stock,
        "ssh": {"user": "root", "path_in_data_image": KEY_PATH_IN_IMAGE},
        "notes": [
            "Data image is personal: it contains the owner's public key.",
            "Use MT6582_preserve_data_scatter.txt for later updates.",
        ],
    }
    (output / "manifest.json").write_text(json.dumps(document, indent=2) + "\n")


def write_sums(output: Path) -> None:
    """Write SHA256SUMS over every regular file except the sums themselves."""
    lines = []
    for path in sorted(output.rglob("*")):
        if path.is_file() and path.name != "SHA256SUMS":
            lines.append(f"{sha256(path)}  {path.relative_to(output)}\n")
    (output / "SHA256SUMS").write_text("".join(lines))


def main() -> None:
    """Entry point: verify inputs, assemble the package, print a JSON receipt."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--release", type=Path, required=True,
                        help="released first-install zip or its unpacked folder")
    parser.add_argument("--output", type=Path, required=True,
                        help="new folder to create")
    parser.add_argument("--public-key", type=Path,
                        default=Path.home() / ".ssh" / "y2_ed25519.pub",
                        help="owner SSH public key written into the data image")
    parser.add_argument("--stock-system", type=Path,
                        help="optional stock system.img to include for radio firmware")
    args = parser.parse_args()

    if args.output.exists():
        fail(f"output folder already exists: {args.output}")
    staging = args.output.parent / f".{args.output.name}.building-{os.getpid()}"
    if staging.exists():
        fail(f"staging folder already exists: {staging}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    staging.mkdir()
    output = staging
    published = False

    def _discard_staging() -> None:
        if not published:
            shutil.rmtree(staging, ignore_errors=True)

    atexit.register(_discard_staging)
    release = locate_release(args.release.resolve())
    manifest = load_manifest(release)
    log(f"release {manifest['release_version']} ({manifest.get('kernel_version')})")
    payloads = verify_payloads(release, manifest)
    verify_scatter(release / "MT6582_Android_scatter.txt")
    verify_preserving_scatter(release / "MT6582_preserve_data_scatter.txt")

    key_text = validate_public_key(args.public_key.read_text())
    stock = check_stock_system(args.stock_system.resolve()) if args.stock_system else None

    for partition, spec in EXPECTED.items():
        shutil.copyfile(payloads[partition], output / spec["file"])
    shutil.copyfile(release / "MT6582_Android_scatter.txt", output / "MT6582_Android_scatter.txt")
    shutil.copyfile(release / "MT6582_preserve_data_scatter.txt",
                    output / "MT6582_preserve_data_scatter.txt")

    log("injecting owner key into the data image")
    inject_key(output / "Y2DATA.img", key_text)
    check_data_image(output / "Y2DATA.img")

    if stock:
        (output / "stock").mkdir()
        shutil.copyfile(args.stock_system.resolve(), output / "stock" / "system.img")
        stock["sha256"] = sha256(output / "stock" / "system.img")

    write_readme(output, manifest, bool(stock))
    write_mtk_script(output)
    build_manifest(output, manifest, payloads, stock)
    write_sums(output)
    # This builder copies the boot images rather than repacking them, but it
    # must still reject a release whose boot/recovery bytes are malformed.
    try:
        boot_image_check.verify_images(output)
    except boot_image_check.CheckError as exc:
        fail(f"boot image verification failed:\n{exc}")
    output.rename(args.output)
    output = args.output
    published = True
    shutil.rmtree(staging, ignore_errors=True)

    receipt = {
        "output": str(args.output),
        "release_version": manifest["release_version"],
        "kernel_version": manifest.get("kernel_version"),
        "partitions": list(EXPECTED),
        "public_key_sha256": hashlib.sha256(key_text.encode()).hexdigest(),
        "ssh_user": "root",
        "stock_included": bool(stock),
        "files": {p.name: p.stat().st_size for p in sorted(args.output.iterdir()) if p.is_file()},
    }
    print(json.dumps(receipt, indent=2))


if __name__ == "__main__":
    main()
