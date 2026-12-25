#!/usr/bin/env python3
"""Host checks for Classic charging art, LOGO pack, and boot branding."""
from __future__ import annotations

import importlib.util
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
POC = ROOT / "firmware/poc"
sys.path.insert(0, str(ROOT / "firmware"))


def load(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main() -> int:
    logo_mod = load("make_iridium_logo", POC / "make-iridium-logo.py")
    stock = logo_mod.stock_logo()
    pics = logo_mod.parse(stock.read_bytes())
    assert len(pics) == 39

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        out = tmp / "logo.bin"
        py = "/opt/homebrew/bin/python3.12" if Path("/opt/homebrew/bin/python3.12").is_file() else sys.executable
        subprocess.run(
            [py, str(POC / "make-iridium-logo.py"), "--out", str(out)],
            check=True,
        )
        built = logo_mod.parse(out.read_bytes())
        assert built[0] == built[38]
        assert built[0] != pics[0]
        assert built[4] == pics[4]  # digit sprites stay
        assert built[37] != pics[37]
        assert out.stat().st_size == 0x300000
        # Wordmark is not the Innioasis navy-only field: some non-navy pixels.
        navy = built[0][:2]
        assert any(built[0][i : i + 2] != navy for i in range(0, len(built[0]), 64))

        pkg = load("make_flash_package", ROOT / "firmware/make-flash-package.py")
        scatter = tmp / "MT6582_Android_scatter.txt"
        scatter.write_text(
            (ROOT / "firmware/.cache/poc/release/MT6582_Android_scatter.txt").read_text()
        )
        pkg.enable_logo_scatter(scatter)
        rows = {r["partition_name"]: r for r in pkg.scatter_all_rows(scatter)}
        assert rows["LOGO"]["is_download"] == "true"
        assert rows["LOGO"]["file_name"] == "logo.bin"
        assert rows["PRELOADER"]["is_download"] == "false"
        assert rows["UBOOT"]["is_download"] == "false"

    # Render one charging frame and one boot frame on the host.
    src = r"""
#include "iridium-charge-render.h"
#include <stdio.h>
int main(void) {
    static uint32_t chg[320*240], boot[320*240];
    ir_charge_screen(chg, "Charging", 80, 0, 0);
    ir_boot_screen_brand(boot, "Starting Iridium", 0);
    FILE *f = fopen("/tmp/chg-host.ppm", "wb");
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320*240; i++) {
        unsigned p = chg[i];
        fputc((p>>16)&255, f); fputc((p>>8)&255, f); fputc(p&255, f);
    }
    fclose(f);
    f = fopen("/tmp/boot-full.ppm", "wb");
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320*240; i++) {
        unsigned p = boot[i];
        fputc((p>>16)&255, f); fputc((p>>8)&255, f); fputc(p&255, f);
    }
    fclose(f);
    ir_boot_screen_brand(boot, "Starting Iridium", 1);
    f = fopen("/tmp/boot-apple.ppm", "wb");
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320*240; i++) {
        unsigned p = boot[i];
        fputc((p>>16)&255, f); fputc((p>>8)&255, f); fputc(p&255, f);
    }
    fclose(f);
    return 0;
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        cfile = Path(tmp) / "draw.c"
        exe = Path(tmp) / "draw"
        cfile.write_text(src)
        subprocess.run(
            ["cc", "-std=gnu99", "-O2", "-I", str(POC), "-o", str(exe), str(cfile)],
            check=True,
        )
        subprocess.run([str(exe)], check=True)
    for name in ("/tmp/chg-host.ppm", "/tmp/boot-full.ppm", "/tmp/boot-apple.ppm"):
        data = Path(name).read_bytes()
        assert data.startswith(b"P6\n320 240\n255\n")
        assert len(data) > 320 * 240
    # Full boot wordmark and Apple boot must differ.
    assert Path("/tmp/boot-full.ppm").read_bytes() != Path("/tmp/boot-apple.ppm").read_bytes()
    print("PASS test-charge-boot")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
