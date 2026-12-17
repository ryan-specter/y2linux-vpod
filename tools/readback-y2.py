#!/usr/bin/env python3
"""Read back the Innioasis Y2 eMMC with the MTKclient bundled in Innioasis Updater CE.

Run this with the Updater CE Python:

  "/Applications/Innioasis Updater.app/Contents/Resources/python/bin/python3" \
      tools/readback-y2.py firmware/out/y2-readback-20261217

The script waits for the Y2 in BROM/preloader mode, uploads the DA, and reads
only. It never writes to the device. It saves:

  user-full.bin   EMMC_USER, from offset 0 to the end of the user area
  PRELOADER.bin   EMMC_BOOT_1, 4 MiB
  BOOT2.bin       EMMC_BOOT_2, 4 MiB
  pmt.bin         the partition table at the end of EMMC_USER
  pmt.json        the PMT entries (name, offset, size)
"""
import argparse
import json
import logging
import os
import sys
from pathlib import Path

UPDATER_APP = Path("/Applications/Innioasis Updater.app/Contents/Resources/app")
MTKCLIENT = UPDATER_APP / "vendor" / "mtkclient"
REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_PRELOADER = REPO_ROOT / "wifi-enabled-system-rom-for-y2" / "preloader_eastaeon82_wet_kk.bin"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("outdir", type=Path, help="directory for the readback files")
    parser.add_argument("--preloader", type=Path, default=DEFAULT_PRELOADER,
                        help="Y2 preloader used to enter preloader mode (default: %(default)s)")
    args = parser.parse_args()
    outdir = args.outdir.resolve()
    outdir.mkdir(parents=True, exist_ok=True)
    preloader = args.preloader.resolve()
    if not preloader.is_file():
        print(f"preloader file not found: {preloader}", file=sys.stderr)
        return 1

    for path in (str(UPDATER_APP), str(MTKCLIENT)):
        if path not in sys.path:
            sys.path.insert(0, path)
    try:
        import src.mtk_api as mtk_api
    except Exception as exc:
        print(f"cannot import Updater CE mtk_api: {exc}", file=sys.stderr)
        return 1

    print(f"using preloader: {preloader}", flush=True)
    print("waiting for the Y2: power it off, connect USB (no button for preloader mode; hold Volume Up for BROM)", flush=True)
    logging.basicConfig(level=logging.INFO, stream=sys.stderr, format="%(name)s: %(message)s")
    mtk = mtk_api.init(loglevel=logging.INFO, preloader=str(preloader))
    if mtk is None:
        print("mtk_api.init failed", file=sys.stderr)
        return 1

    def on_connected():
        print("handshake complete; uploading the download agent", flush=True)

    mtk, da_handler = mtk_api.connect(mtk, str(outdir), on_connected)
    if mtk is None or da_handler is None:
        print("no connection", file=sys.stderr)
        return 1

    try:
        storage = mtk.daloader.daconfig.storage
        emmc = mtk.daloader.daconfig.legacy_storage.emmc
        flashsize = storage.flashsize
        boot1 = emmc.m_emmc_boot1_size
        boot2 = emmc.m_emmc_boot2_size
        print(f"DA ready: storage={storage.flashtype} user={hex(flashsize)} "
              f"boot1={hex(boot1)} boot2={hex(boot2)}", flush=True)

        print("reading PMT ...", flush=True)
        pmt_data, parts = mtk.daloader.get_gpt()
        if pmt_data:
            (outdir / "pmt.bin").write_bytes(pmt_data)
        if parts:
            plist = []
            for part in parts:
                offset = part.sector * 0x200
                size = part.sectors * 0x200
                plist.append({"name": part.name, "offset": offset, "size": size})
                print(f"  {part.name:12s} offset=0x{offset:x} size=0x{size:x}", flush=True)
            (outdir / "pmt.json").write_text(json.dumps(plist, indent=2) + "\n")
        else:
            print("warning: no PMT entries returned", flush=True)

        print(f"reading EMMC_USER full image ({flashsize} bytes) ...", flush=True)
        if not mtk.daloader.readflash(addr=0, length=flashsize,
                                      filename=str(outdir / "user-full.bin"),
                                      parttype="user", display=True):
            print("EMMC_USER read failed", file=sys.stderr)
            return 1

        print(f"reading EMMC_BOOT_1 ({boot1} bytes) ...", flush=True)
        if not mtk.daloader.readflash(addr=0, length=boot1,
                                      filename=str(outdir / "PRELOADER.bin"),
                                      parttype="boot1", display=True):
            print("EMMC_BOOT_1 read failed", file=sys.stderr)
            return 1

        if boot2:
            print(f"reading EMMC_BOOT_2 ({boot2} bytes) ...", flush=True)
            if not mtk.daloader.readflash(addr=0, length=boot2,
                                          filename=str(outdir / "BOOT2.bin"),
                                          parttype="boot2", display=True):
                print("EMMC_BOOT_2 read failed", file=sys.stderr)
                return 1

        print("readback complete", flush=True)
        return 0
    finally:
        try:
            mtk_api.close_port(mtk)
        except Exception:
            pass


if __name__ == "__main__":
    sys.exit(main())
