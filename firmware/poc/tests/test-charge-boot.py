#!/usr/bin/env python3
"""Host checks for Classic charging art, LOGO pack, and boot branding."""
from __future__ import annotations

import importlib.util
import math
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

        def lum(frame, x, y):
            px = struct.unpack_from("<H", frame, (y * 480 + x) * 2)[0]
            return ((px >> 11) & 31) * 8 + ((px >> 5) & 63) * 4 + (px & 31) * 8

        for frame in (built[0], built[38]):
            assert lum(frame, 240, 261) > lum(frame, 240, 200) + 60, \
                "boot frame has no centred white ellipsis dot"

        # The 480x360 LOGO ellipsis keeps the 1.5x scaled 10.5 px pitch:
        # three dots centred at 229.5, 240 and 250.5 on row 261.
        for frame in (built[0], built[38]):
            xs = [x for x in range(220, 262) if lum(frame, x, 261) - lum(frame, x, 255) > 20]
            groups = []
            for x in xs:
                if not groups or x != groups[-1][1] + 1:
                    groups.append([x, x])
                else:
                    groups[-1][1] = x
            assert len(groups) == 3, f"LOGO ellipsis has {len(groups)} dots, not 3"
            centres = [(a + b) / 2 for a, b in groups]
            assert all(abs(c - e) <= 0.6 for c, e in zip(centres, (229.5, 240.0, 250.5))), centres
            assert all(9.8 <= centres[i + 1] - centres[i] <= 11.2 for i in range(2)), centres
            assert 25 <= groups[-1][1] - groups[0][0] + 1 <= 27

        # Single-firmware packages carry the clean Classic Apple logo instead
        # of the Iridium wordmark. Both static boot frames show the logo and a
        # centred "..." where the animated throbber turns.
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

    # Power-on gesture gate: a normal boot needs a 1.5 s Power hold; a release
    # before that fails, with or without the key still down at 1.5 s, and a
    # press released before Linux saw it is a short press.
    gate_src = r"""
#include "iridium-power-gate.h"
#include <assert.h>
int main(void) {
    struct ir_power_gate g;
    assert(ir_power_on_gate_needed(0, false));
    assert(ir_power_on_gate_needed(1, false));
    assert(ir_power_on_gate_needed(3, false));
    assert(!ir_power_on_gate_needed(2, false));
    assert(!ir_power_on_gate_needed(4, false));
    assert(!ir_power_on_gate_needed(5, false));
    assert(!ir_power_on_gate_needed(6, false));
    assert(!ir_power_on_gate_needed(7, false));
    assert(!ir_power_on_gate_needed(0, true));
    ir_power_gate_start(&g, false, 1000);
    assert(g.state == IR_POWER_GATE_FAILED);
    ir_power_gate_start(&g, true, 1000);
    assert(ir_power_gate_step(&g, true, 2499) == IR_POWER_GATE_HOLDING);
    assert(ir_power_gate_step(&g, false, 2499) == IR_POWER_GATE_FAILED);
    assert(ir_power_gate_step(&g, true, 5000) == IR_POWER_GATE_FAILED);
    ir_power_gate_start(&g, true, 1000);
    assert(ir_power_gate_step(&g, false, 2500) == IR_POWER_GATE_DONE);
    assert(ir_power_gate_step(&g, true, 2600) == IR_POWER_GATE_DONE);
    ir_power_gate_start(&g, true, 1000);
    assert(ir_power_gate_step(&g, true, 2500) == IR_POWER_GATE_DONE);
    assert(ir_power_gate_step(&g, false, 2600) == IR_POWER_GATE_DONE);
    /* The boot uses clock origin 0 (Linux uptime): held to 1.5 s passes,
     * earlier release fails, and a key already up at first look fails. */
    ir_power_gate_start(&g, true, 0);
    assert(ir_power_gate_step(&g, true, 1499) == IR_POWER_GATE_HOLDING);
    assert(ir_power_gate_step(&g, true, 1500) == IR_POWER_GATE_DONE);
    ir_power_gate_start(&g, true, 0);
    assert(ir_power_gate_step(&g, false, 1499) == IR_POWER_GATE_FAILED);
    return 0;
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        gfile = Path(tmp) / "gate.c"
        gexe = Path(tmp) / "gate"
        gfile.write_text(gate_src)
        subprocess.run(
            ["cc", "-std=gnu99", "-O2", "-I", str(POC), "-o", str(gexe), str(gfile)],
            check=True,
        )
        subprocess.run([str(gexe)], check=True)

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
    ir_boot_screen_loading_brand(boot, 0, 0);
    write_ppm("/tmp/boot-full.ppm", boot);
    ir_boot_screen_loading_brand(boot, 0, 1);
    write_ppm("/tmp/boot-full-spin.ppm", boot);
    ir_boot_screen_loading_brand(boot, 0, 12);
    write_ppm("/tmp/boot-full-loop.ppm", boot);
    for (int f = 0; f < 12; f++) {
        char path[64];
        ir_boot_screen_loading_brand(boot, 1, f);
        snprintf(path, sizeof path, "/tmp/boot-apple-spin%d.ppm", f);
        write_ppm(path, boot);
        if (f == 0) write_ppm("/tmp/boot-apple.ppm", boot);
    }
    ir_boot_brand(boot, 1);
    write_ppm("/tmp/boot-apple-nospin.ppm", boot);
    ir_boot_screen_static_brand(boot, 1);
    write_ppm("/tmp/boot-static.ppm", boot);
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
        "/tmp/boot-full.ppm", "/tmp/boot-full-spin.ppm", "/tmp/boot-full-loop.ppm",
        "/tmp/boot-apple.ppm", "/tmp/boot-apple-nospin.ppm", "/tmp/boot-static.ppm"] + [
        f"/tmp/boot-apple-spin{i}.ppm" for i in range(12)]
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
    boot_full = Path("/tmp/boot-full.ppm").read_bytes()
    boot_spin = Path("/tmp/boot-full-spin.ppm").read_bytes()
    boot_loop = Path("/tmp/boot-full-loop.ppm").read_bytes()
    assert boot_full != Path("/tmp/boot-apple.ppm").read_bytes()
    # The loading throbber changes from frame to frame and loops after 12.
    assert boot_full != boot_spin
    assert boot_full == boot_loop

    # The Tiger throbber is the 20 px, 12-capsule wheel at (160, 174), not the
    # old 34 px star; its centre is open. The static screen draws three clean
    # dots on the same centre (17 px overall) instead of a frozen wheel.
    def body(path):
        return Path(path).read_bytes().split(b"\n", 3)[3]

    def bbox(a, b):
        xs, ys = [], []
        for y in range(240):
            for x in range(320):
                i = (y * 320 + x) * 3
                if a[i : i + 3] != b[i : i + 3]:
                    xs.append(x)
                    ys.append(y)
        assert xs and ys
        return min(xs), max(xs), min(ys), max(ys)

    brand = body("/tmp/boot-apple-nospin.ppm")
    spins = [body(f"/tmp/boot-apple-spin{i}.ppm") for i in range(12)]
    apple = spins[0]
    apple3 = spins[3]
    static = body("/tmp/boot-static.ppm")
    x0, x1, y0, y1 = bbox(apple, brand)
    assert 19 <= x1 - x0 + 1 <= 22 and 19 <= y1 - y0 + 1 <= 22, (x0, x1, y0, y1)
    assert abs((x0 + x1) / 2 - 160) <= 1 and abs((y0 + y1) / 2 - 174) <= 1
    i = (174 * 320 + 160) * 3
    assert apple[i : i + 3] == brand[i : i + 3], "throbber centre is not open"

    # Twelve radial capsules at 30-degree pitch fill the wheel; the brightest
    # (head) capsule is at the top in frame 0 and 90 degrees clockwise in
    # frame 3.
    def delta(frame, x, y):
        i = (y * 320 + x) * 3
        return sum(abs(frame[i + k] - brand[i + k]) for k in range(3)) / 3.0

    # Accumulate the brightest view of each pixel over all 12 frames: every
    # capsule is the head (full white) in one frame, so the tail fade cannot
    # hide one. Probe all twelve capsule axes and the gaps between them.
    def comp_delta(x, y):
        return max(delta(f, x, y) for f in spins)

    def at(angle, radius):
        a = math.radians(angle)
        return int(math.floor(160 + math.cos(a) * radius)), int(math.floor(174 + math.sin(a) * radius))

    for k in range(12):
        angle = -90 + 30 * k
        cap = max(comp_delta(*at(angle + d, r)) for d in (-5, 0, 5) for r in (6, 7, 8, 9))
        gap = max(comp_delta(*at(angle + 15, r)) for r in (6, 7, 8, 9))
        assert cap > 100 and cap >= 3 * max(gap, 1), \
            f"capsule {k} at {angle % 360} deg missing or merged with its neighbour: {cap:.1f} vs gap {gap:.1f}"

    def head_angle(frame_src):
        d = []
        for y in range(160, 189):
            for x in range(146, 175):
                dx, dy = x - 160, y - 174
                if 24 <= dx * dx + dy * dy <= 112:
                    v = delta(frame_src, x, y)
                    if v > 4:
                        d.append((v, dx, dy))
        d.sort(reverse=True)
        top = d[:8]
        sx = sum(v * dx for v, dx, dy in top)
        sy = sum(v * dy for v, dx, dy in top)
        return math.degrees(math.atan2(sy, sx))

    def angle_diff(a, b):
        return (a - b + 180) % 360 - 180

    a0 = head_angle(apple)
    a3 = head_angle(apple3)
    assert abs(angle_diff(a0, -90)) <= 20, f"frame 0 head is at {a0:.1f} degrees, not top"
    assert abs(angle_diff(a3, 0)) <= 20, f"frame 3 head is at {a3:.1f} degrees, not right"
    assert 60 <= angle_diff(a3, a0) <= 120, f"head did not turn clockwise: {a0:.1f} -> {a3:.1f}"
    sx0, sx1, sy0, sy1 = bbox(static, brand)
    assert 16 <= sx1 - sx0 + 1 <= 19 and 3 <= sy1 - sy0 + 1 <= 4, (sx0, sx1, sy0, sy1)
    row = [static[(174 * 320 + x) * 3 : (174 * 320 + x) * 3 + 3] !=
           brand[(174 * 320 + x) * 3 : (174 * 320 + x) * 3 + 3] for x in range(320)]
    groups = sum(1 for x in range(1, 320) if row[x] and not row[x - 1])
    assert groups == 3, f"static ellipsis has {groups} dots, not 3"
    print("PASS test-charge-boot")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
