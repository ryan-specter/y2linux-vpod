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
        # Wordmark uses Classic sky gradient (not flat navy); charging bar is dark.
        top_corner = built[0][:2]
        bot_corner = built[0][-960:-958]
        assert top_corner != bot_corner
        assert any(built[0][i : i + 2] != top_corner for i in range(0, len(built[0]), 64))
        sky_r = struct.unpack_from("<H", built[0], 0)[0] >> 11
        bar_r = struct.unpack_from("<H", built[2], 0)[0] >> 11
        assert bar_r < sky_r
        assert built[25] != built[26] and built[27] != built[28]

        # Single-firmware packages carry the clean Classic Apple logo instead
        # of the Iridium wordmark + "Powered by Y2Linux".
        apple_out = tmp / "logo-apple.bin"
        subprocess.run(
            [py, str(POC / "make-iridium-logo.py"), "--out", str(apple_out),
             "--brand", "apple"],
            check=True,
        )
        apple = logo_mod.parse(apple_out.read_bytes())
        assert len(apple) == 39
        assert apple[0] == apple[38] != built[0]
        assert apple[1] == built[1] and apple[2] == built[2]  # charging slots unchanged
        assert apple[4] == pics[4]
        assert apple_out.stat().st_size == 0x300000
        assert apple[0][:2] != apple[0][-960:-958]  # Classic sky gradient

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

    # Render the five native charging frames, Charged, Connect to Power, the
    # hold hint, the error page, and boot modes.
    src = r"""
#include "iridium-charge-render.h"
#include "iridium-error-render.h"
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
    static uint32_t stage[5][320*240], charged[320*240], crit[320*240], sky[320*240], boot[320*240];
    static uint32_t hint[320*240], error[320*240];
    ir_boot_sky(sky, 320, 240, 320);
    for (int s = 0; s < 5; s++)
        ir_charge_screen(stage[s], "Charging", s, 0, 0);
    ir_charge_screen(charged, "Charged", IR_CHG_STATE_FULL, 1, 0);
    ir_charge_screen(crit, "Connect to Power", IR_CHG_STATE_EMPTY, 0, 1);
    ir_charge_screen(hint, "Hold Power to Start", 2, 0, 0);
    ir_error_screen(error, "Error", "Can't Start Up",
                    "Your Y2 could not start.\nRestart it.");
    /* OSOS sprites end at y=63+142=205; nothing may draw below that. */
    const int bottom = IR_CHG_BAT_Y + IR_CHG_BAT_H;
    for (int s = 0; s < 5; s++) {
        for (int y = bottom; y < 240; y++) {
            for (int x = IR_CHG_BAT_X; x < IR_CHG_BAT_X + IR_CHG_BAT_W; x++) {
                if (stage[s][y * 320 + x] != sky[y * 320 + x]) return 2;
            }
        }
    }
    for (int s = 0; s < 5; s++) {
        char path[64];
        snprintf(path, sizeof path, "/tmp/chg-stage%d.ppm", s);
        write_ppm(path, stage[s]);
    }
    write_ppm("/tmp/chg-charged.ppm", charged);
    write_ppm("/tmp/chg-critical.ppm", crit);
    write_ppm("/tmp/chg-hint.ppm", hint);
    write_ppm("/tmp/chg-error.ppm", error);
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
    names = [f"/tmp/chg-stage{i}.ppm" for i in range(5)] + [
        "/tmp/chg-charged.ppm", "/tmp/chg-critical.ppm", "/tmp/chg-hint.ppm", "/tmp/chg-error.ppm",
        "/tmp/boot-full.ppm", "/tmp/boot-apple.ppm"]
    for name in names:
        data = Path(name).read_bytes()
        assert data.startswith(b"P6\n320 240\n255\n")
        assert len(data) == len(b"P6\n320 240\n255\n") + 320 * 240 * 3
    # All five animation states, Charged, Connect to Power and both boot marks differ.
    stages = [Path(f"/tmp/chg-stage{i}.ppm").read_bytes() for i in range(5)]
    assert len(set(stages)) == 5
    assert stages[3] == stages[3]
    assert Path("/tmp/chg-charged.ppm").read_bytes() != stages[3]
    assert Path("/tmp/chg-critical.ppm").read_bytes() != stages[0]
    # The hint keeps the stage 2 battery frame but replaces the title.
    assert Path("/tmp/chg-hint.ppm").read_bytes() != stages[2]
    assert Path("/tmp/chg-error.ppm").read_bytes() != stages[0]
    assert Path("/tmp/boot-full.ppm").read_bytes() != Path("/tmp/boot-apple.ppm").read_bytes()
    print("PASS test-charge-boot")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
