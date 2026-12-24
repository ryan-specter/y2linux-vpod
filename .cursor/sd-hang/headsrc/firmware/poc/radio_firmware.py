"""The Y2's radio firmware, taken from the owner's own stock system.img.

Wi-Fi, Bluetooth and FM on the Y2 need small firmware files that only the
stock Innioasis firmware carries. Y2Linux installs them from the owner's copy
(`y2-platform firmware install <system.img or folder>`), and the stock GUI used
to start that from a "Firmware" folder over MTP. Without that GUI the vPod
does it: this module extracts the reviewed files at package build time, and
S90conduit hands them to Y2Linux's installer at the next start.

The files are proprietary. They are read from the owner's stock image at
package build time and staged only into the package; this project's source
control holds none of them. EXPECTED lists the SHA-256 that Y2Linux's
installer accepts for each file (the same values are compiled into
y2-platform); a file with any other content is refused here as well.
"""
import hashlib
import struct
import subprocess
import tempfile
from pathlib import Path

# name in the package folder -> (path in the stock system image, SHA-256)
EXPECTED = {
    "WIFI_RAM_CODE_MT6582": ("/etc/firmware/WIFI_RAM_CODE_MT6582",
                             "4def37522e2bfd2d4b78e01bf9f567a37e3f67ab3d7b6646ffb317f5b2b49b82"),
    "WMT_SOC.cfg": ("/etc/firmware/WMT_SOC.cfg",
                    "cea0a94b8a88e9c24e6835446ebc3106d7b100c3709ea98e8bb7368689c8a2b5"),
    "mt6572_82_patch_e1_0_hdr.bin": ("/etc/firmware/mt6572_82_patch_e1_0_hdr.bin",
                                     "fa3be4a92540296de512d64f56272746be10bdfa2db571c8ceada2d40cd616f0"),
    "mt6572_82_patch_e1_1_hdr.bin": ("/etc/firmware/mt6572_82_patch_e1_1_hdr.bin",
                                     "96eb25489305bd472805db1da33bcc0acd37b5bb21cceda98d7e88ba1179ca37"),
    "modem_1_2g_n.img": ("/etc/firmware/modem_1_2g_n.img",
                         "5059775975cbf6ab74c43978ca8f65d9a274b83585f456134e39b09f6dc7a4f1"),
    "mt6627_fm_v1_patch.bin": ("/etc/firmware/mt6627/mt6627_fm_v1_patch.bin",
                               "ba35c74d26660729caf83b41a567e700f633b6c99384dfa6cbb3c17ceb767e26"),
    "mt6627_fm_v1_coeff.bin": ("/etc/firmware/mt6627/mt6627_fm_v1_coeff.bin",
                               "d32f4a16b35f950ed1a57f2ae88f77ac4b5674d5c4210b65f6fe7912901fd8db"),
}

# The two board defaults Y2Linux's installer also requires: records of the
# stock Wi-Fi/Bluetooth NVRAM reader library, with the default addresses
# cleared. They are derived here exactly as the installer derives them from a
# system.img, so a folder install accepts them.
CUSTOM_LIBRARY = ("/lib/libcustom_nvram.so",
                  "c6460e9649f539b56449dc19f8d20771402f539be9e73340a74a9ccf45287397")
DEFAULTS = {
    "WIFI.defaults": "eb5e87224e3a493e825179f547fc13924f564a42730ea821b4359b5b36f4defe",
    "BT.defaults": "f224ff4abfb45a612ef03249e87e4ecfa44b7c1f9f19ee3cc78ae354764d9472",
}


def board_defaults(custom: bytes) -> dict:
    """WIFI.defaults and BT.defaults from the stock reader library: the Wi-Fi
    record at 0x5a8e (512 bytes; header 0x104/0, byte 196 = 1) with its MAC
    (bytes 4-9) cleared, and the Bluetooth record at 0x3a18 (64 bytes) with its
    address (bytes 0-5) cleared. Raises SystemExit on another layout."""
    wifi = bytearray(custom[0x5a8e:0x5c8e])
    bt = bytearray(custom[0x3a18:0x3a58])
    if (not custom.startswith(b"\x7fELF\x01\x01\x01") or len(wifi) < 198 or
            struct.unpack_from("<HH", wifi, 0) != (0x104, 0) or wifi[196:198] != b"\x01\x00"):
        raise SystemExit("the stock NVRAM reader library has another layout")
    wifi[4:10] = bytes(6)
    bt[0:6] = bytes(6)
    return {"WIFI.defaults": bytes(wifi), "BT.defaults": bytes(bt)}


SPARSE_MAGIC = 0xED26FF3A
CHUNK_RAW, CHUNK_FILL, CHUNK_DONT_CARE, CHUNK_CRC = 0xCAC1, 0xCAC2, 0xCAC3, 0xCAC4


def unsparse(src: Path, dst: Path) -> None:
    """Expand an Android sparse image into a plain file system image.
    Header: magic, version, header and chunk-header sizes, block size, block
    and chunk counts; each chunk is raw data, a 4-byte fill pattern, a hole,
    or a CRC (skipped)."""
    with open(src, "rb") as f, open(dst, "wb") as out:
        (magic, _major, _minor, hdr_size, chunk_hdr_size, blk_size,
         total_blks, total_chunks, _crc) = struct.unpack("<IHHHHIIII", f.read(28))
        if magic != SPARSE_MAGIC:
            raise ValueError(f"{src}: not a sparse image")
        f.seek(hdr_size)
        for _ in range(total_chunks):
            ctype, _res, blocks, total = struct.unpack("<HHII", f.read(12))
            f.seek(chunk_hdr_size - 12, 1)
            size = blocks * blk_size
            body = total - chunk_hdr_size
            if ctype == CHUNK_RAW:
                remaining = size
                while remaining:
                    piece = f.read(min(remaining, 1 << 20))
                    out.write(piece)
                    remaining -= len(piece)
            elif ctype == CHUNK_FILL:
                pattern = f.read(4)
                out.write(pattern * (size // 4))
            elif ctype == CHUNK_DONT_CARE:
                out.seek(size, 1)
            elif ctype == CHUNK_CRC:
                f.seek(body, 1)
            else:
                raise ValueError(f"{src}: unknown sparse chunk {ctype:#x}")
        out.truncate(total_blks * blk_size)


def extract(system_img: Path, dest: Path) -> list:
    """Extract and check the reviewed files from a stock system.img (sparse or
    plain ext4) into dest, with a SHA256SUMS list. Returns the file names.
    Raises SystemExit when a file is missing or has other content."""
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        image = system_img
        with open(system_img, "rb") as f:
            if struct.unpack("<I", f.read(4))[0] == SPARSE_MAGIC:
                image = Path(tmp) / "system.ext4"
                unsparse(system_img, image)
        sums = []
        for name, (path, digest) in EXPECTED.items():
            out = dest / name
            # A build root can contain spaces; debugfs splits its -R command
            # itself, so the destination has to be quoted as one argument.
            subprocess.run(["debugfs", "-R", f'dump {path} "{out}"', str(image)],
                           capture_output=True, check=False)
            if not out.exists():
                raise SystemExit(f"{system_img}: no {path}")
            got = hashlib.sha256(out.read_bytes()).hexdigest()
            if got != digest:
                out.unlink()
                raise SystemExit(f"{system_img}: {path} is not the reviewed file (sha256 {got})")
            sums.append(f"{digest}  {name}\n")
        lib = Path(tmp) / "libcustom_nvram.so"
        subprocess.run(["debugfs", "-R", f'dump {CUSTOM_LIBRARY[0]} "{lib}"', str(image)],
                       capture_output=True, check=False)
        if not lib.exists() or hashlib.sha256(lib.read_bytes()).hexdigest() != CUSTOM_LIBRARY[1]:
            raise SystemExit(f"{system_img}: {CUSTOM_LIBRARY[0]} is missing or not the reviewed file")
        for name, data in board_defaults(lib.read_bytes()).items():
            got = hashlib.sha256(data).hexdigest()
            if got != DEFAULTS[name]:
                raise SystemExit(f"{system_img}: derived {name} is not the reviewed one (sha256 {got})")
            (dest / name).write_bytes(data)
            sums.append(f"{got}  {name}\n")
        (dest / "SHA256SUMS").write_text("".join(sums))
    return list(EXPECTED) + list(DEFAULTS)


if __name__ == "__main__":
    import sys
    if len(sys.argv) != 3:
        raise SystemExit("usage: radio_firmware.py SYSTEM_IMG DEST_DIR")
    print("\n".join(extract(Path(sys.argv[1]), Path(sys.argv[2]))))
