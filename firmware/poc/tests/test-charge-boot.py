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
        assert len(built) == 39
        assert built[0] == built[38]
        assert built[0] != pics[0]
        assert built[4] == pics[4]  # digit sprites stay
        assert built[1] != pics[1]
        assert built[2] != pics[2]
        assert built[37] != pics[37]
        assert built[1] == built[3]
        assert out.stat().st_size == 0x300000
        # Wordmark uses Classic sky gradient (not flat navy), and charging bar is metallic gradient.
        top_corner = built[0][:2]
        bot_corner = built[0][-960:-958]
        assert top_corner != bot_corner
        assert any(built[0][i : i + 2] != top_corner for i in range(0, len(built[0]), 64))
        bar_row0 = built[2][:4]
        bar_row29 = built[2][29 * 480 * 2 : 29 * 480 * 2 + 4]
        assert bar_row0 != bar_row29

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

    # Render Charging, Charged, Connect to Power, boot-full, and boot-apple on the host.
    src = r"""
#include "iridium-charge-render.h"
#include <stdio.h>
static void write_ppm(const char *path, const uint32_t *buf) {
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320*240; i++) {
        unsigned p = buf[i];
        fputc((p>>16)&255, f); fputc((p>>8)&255, f); fputc(p&255, f);
    }
    fclose(f);
}
int main(void) {
    static uint32_t chg[320*240], full[320*240], crit[320*240], sky[320*240], boot[320*240];
    ir_boot_sky(sky, 320, 240, 320);
    ir_charge_screen(chg, "Charging", 80, 0, 0);
    ir_charge_screen(full, "Charged", IR_CHG_BAT_W, 1, 0);
    ir_charge_screen(crit, "Connect to Power", 0, 0, 1);
    /* Verify no redundant reflection artifact below OSOS sprite bottom (y=64+142=206..239). */
    for (int y = 206; y < 240; y++) {
        for (int x = IR_CHG_BAT_X; x < IR_CHG_BAT_X + IR_CHG_BAT_W; x++) {
            if (chg[y * 320 + x] != sky[y * 320 + x]) return 2;
            if (full[y * 320 + x] != sky[y * 320 + x]) return 3;
        }
    }
    write_ppm("/tmp/chg-host.ppm", chg);
    write_ppm("/tmp/chg-charged.ppm", full);
    write_ppm("/tmp/chg-critical.ppm", crit);
    ir_boot_screen_brand(boot, "Starting Iridium", 0);
    write_ppm("/tmp/boot-full.ppm", boot);
    ir_boot_screen_brand(boot, "Starting Iridium", 1);
    write_ppm("/tmp/boot-apple.ppm", boot);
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
    for name in ("/tmp/chg-host.ppm", "/tmp/chg-charged.ppm", "/tmp/chg-critical.ppm",
                 "/tmp/boot-full.ppm", "/tmp/boot-apple.ppm"):
        data = Path(name).read_bytes()
        assert data.startswith(b"P6\n320 240\n255\n")
        assert len(data) == len(b"P6\n320 240\n255\n") + 320 * 240 * 3
    # Full boot wordmark and Apple boot must differ, and all charging modes must differ.
    assert Path("/tmp/boot-full.ppm").read_bytes() != Path("/tmp/boot-apple.ppm").read_bytes()
    assert Path("/tmp/chg-host.ppm").read_bytes() != Path("/tmp/chg-charged.ppm").read_bytes()
    assert Path("/tmp/chg-host.ppm").read_bytes() != Path("/tmp/chg-critical.ppm").read_bytes()
    print("PASS test-charge-boot")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
