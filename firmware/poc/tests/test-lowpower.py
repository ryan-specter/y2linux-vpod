#!/usr/bin/env python3
"""Host checks for Iridium's clock-only Connect to Power low-power mode."""
from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
POC = ROOT / "firmware/poc"

SRC = r"""
#include "iridium-charge-render.h"
#include "iridium-lowpower-render.h"
#include "iridium-lowpower-logic.h"
#include <stdio.h>

static void write_ppm(const char *path, const uint32_t *buf)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320 * 240; i++) {
        unsigned p = buf[i];
        fputc((p >> 16) & 255, f);
        fputc((p >> 8) & 255, f);
        fputc(p & 255, f);
    }
    fclose(f);
}

int main(void)
{
    static uint32_t light[320 * 240], dark[320 * 240], later[320 * 240];
    ir_lowpower_screen(light, "12:34", 0);
    ir_lowpower_screen(dark, "12:34", 1);
    ir_lowpower_screen(later, "12:35", 0);
    write_ppm("/tmp/lp-light.ppm", light);
    write_ppm("/tmp/lp-dark.ppm", dark);
    write_ppm("/tmp/lp-later.ppm", later);

    struct ir_lp_power p = { .valid = true, .pct = 1, .uv = 3600000, .charging = false };
    if (!ir_lp_should_enter(&p)) return 2;
    p.pct = 2;
    if (ir_lp_should_enter(&p)) return 3;
    p.pct = 3; p.charging = true; p.uv = 3600000;
    if (!ir_lp_should_recover(&p)) return 4;
    p.uv = 3599999;
    if (ir_lp_should_recover(&p)) return 5;
    p.uv = 3600000; p.charging = false;
    if (ir_lp_should_recover(&p)) return 6;
    p.charging = true; p.pct = 2;
    if (ir_lp_should_recover(&p)) return 7;
    return 0;
}
"""


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        cfile = Path(tmp) / "lp.c"
        exe = Path(tmp) / "lp"
        cfile.write_text(SRC)
        subprocess.run(
            ["cc", "-std=gnu99", "-O2", "-Wall", "-Wextra", "-I", str(POC),
             "-o", str(exe), str(cfile)],
            check=True,
        )
        subprocess.run([str(exe)], check=True)
    names = ["/tmp/lp-light.ppm", "/tmp/lp-dark.ppm", "/tmp/lp-later.ppm"]
    data = [Path(n).read_bytes() for n in names]
    header = b"P6\n320 240\n255\n"
    for blob in data:
        assert blob.startswith(header)
        assert len(blob) == len(header) + 320 * 240 * 3
    light, dark, later = data
    assert light != dark, "dark theme must use the darker RepriseOS background"
    assert light != later, "the clock text must update with the time"
    # Light theme is the Classic sky, dark is the RepriseOS dark background.
    lp = len(header)
    lp_bar = lp + (10 * 320 + 160) * 3
    lp_bg = lp + (100 * 320 + 10) * 3
    assert sum(light[lp_bg:lp_bg + 3]) > sum(dark[lp_bg:lp_bg + 3]) + 150
    # Status bar is darker than the sky in the light screen.
    assert sum(light[lp_bar:lp_bar + 3]) < sum(light[lp_bg:lp_bg + 3])
    print("PASS test-lowpower")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
