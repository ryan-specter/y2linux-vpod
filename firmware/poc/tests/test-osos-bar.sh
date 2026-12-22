#!/bin/sh
# The OSOS option bar (volume and every Iridium slider) is the bevel well
# across the whole width with the blue thumb drawn over the filled part, both
# 3-slices of the shipped cap bitmaps in their stored order: row by row, the
# left cap's outer column at the slice's first pixel and the right cap's outer
# column at its last. Drawn at the source height the caps are 1:1, so each cap
# pixel must equal the bitmaps composited exactly: well, then thumb. Light
# uses the White slice (8x29); Dark uses the real OSOS Black slice (6x26).
#
# A cap read column by column instead shows as a stipple of light pixels
# inside the bar's end; a mirrored right cap puts its rim on the inside; a
# thumb that only rounds off at the bar's end leaves a square fill end.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/bar.c" <<'EOF'
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "iridium-osos.h"

#define W 80
#define H 40
#define X 10
#define Y 5
#define BW 60

/* Compare a cap_w x src_h cap at (x0, Y) with the well slice ws (row-major,
 * stride wst, column offset wo) under the thumb cap tc (stride cap_w); tc
 * NULL means no thumb there. Returns the number of wrong pixels. */
static int check(const uint32_t *px, int x0, int cap_w, int src_h,
                 const uint16_t *ws, const uint8_t *wa, int wst, int wo,
                 const uint16_t *tc, const uint8_t *tca, const char *what)
{
    int bad = 0;
    for (int r = 0; r < src_h; r++)
        for (int k = 0; k < cap_w; k++) {
            uint32_t want = 0;
            int wi = r * wst + (wst == 1 ? 0 : wo + k);
            ir_osos_blend(&want, 1, 1, 0, 0, ir_osos_rgb565(ws[wi]), wa[wi]);
            if (tc)
                ir_osos_blend(&want, 1, 1, 0, 0, ir_osos_rgb565(tc[r * cap_w + k]), tca[r * cap_w + k]);
            uint32_t got = px[(Y + r) * W + x0 + k];
            if (got != want) {
                if (bad < 3)
                    fprintf(stderr, "%s: row %d col %d is %06x, expected %06x\n",
                            what, r, k, (unsigned)got, (unsigned)want);
                bad++;
            }
        }
    return bad;
}

int main(void)
{
    static uint32_t px[W * H];
    int bad = 0;

    /* Light: the White 8x29 slice. */
    memset(px, 0, sizeof px);
    ir_osos_bar(px, W, H, X, Y, BW, 29, 0, 0);
    bad += check(px, X, 8, 29, IR_OSOS_BAR_WHITE_WELL_LEFTCAP, IR_OSOS_BAR_WHITE_WELL_LEFTCAP_A, 8, 0,
                 NULL, NULL, "light empty left cap");
    bad += check(px, X + BW - 8, 8, 29, IR_OSOS_BAR_WHITE_WELL_RIGHTCAP, IR_OSOS_BAR_WHITE_WELL_RIGHTCAP_A, 8, 0,
                 NULL, NULL, "light empty right cap");
    memset(px, 0, sizeof px);
    ir_osos_bar(px, W, H, X, Y, BW, 29, 100, 0);
    bad += check(px, X, 8, 29, IR_OSOS_BAR_WHITE_WELL_LEFTCAP, IR_OSOS_BAR_WHITE_WELL_LEFTCAP_A, 8, 0,
                 IR_OSOS_BAR_WHITE_THUMB_LEFTCAP, IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_A, "light full left cap");
    bad += check(px, X + BW - 8, 8, 29, IR_OSOS_BAR_WHITE_WELL_RIGHTCAP, IR_OSOS_BAR_WHITE_WELL_RIGHTCAP_A, 8, 0,
                 IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP, IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP_A, "light full right cap");
    /* Half full: the thumb's rounded end sits where the fill stops (30 px),
     * over the well's centre slice. */
    memset(px, 0, sizeof px);
    ir_osos_bar(px, W, H, X, Y, BW, 29, 50, 0);
    bad += check(px, X + BW / 2 - 8, 8, 29, IR_OSOS_BAR_WHITE_WELL_CENTER, IR_OSOS_BAR_WHITE_WELL_CENTER_A, 1, 0,
                 IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP, IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP_A, "light half fill end");

    /* Dark: the real OSOS Black 6x26 slice with its own alpha edges. */
    memset(px, 0, sizeof px);
    ir_osos_bar(px, W, H, X, Y, BW, 26, 0, 1);
    bad += check(px, X, 6, 26, IR_OSOS_BAR_BLACK_WELL_LEFTCAP, IR_OSOS_BAR_BLACK_WELL_LEFTCAP_A, 6, 0,
                 NULL, NULL, "dark empty left cap");
    bad += check(px, X + BW - 6, 6, 26, IR_OSOS_BAR_BLACK_WELL_RIGHTCAP, IR_OSOS_BAR_BLACK_WELL_RIGHTCAP_A, 6, 0,
                 NULL, NULL, "dark empty right cap");
    memset(px, 0, sizeof px);
    ir_osos_bar(px, W, H, X, Y, BW, 26, 50, 1);
    bad += check(px, X + BW / 2 - 6, 6, 26, IR_OSOS_BAR_BLACK_WELL_CENTER, IR_OSOS_BAR_BLACK_WELL_CENTER_A, 1, 0,
                 IR_OSOS_BAR_BLACK_THUMB_RIGHTCAP, IR_OSOS_BAR_BLACK_THUMB_RIGHTCAP_A, "dark half fill end");
    if (bad) {
        fprintf(stderr, "%d bar pixels differ from the bitmaps\n", bad);
        return 1;
    }
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -I"$poc" -o "$tmp/bar" "$tmp/bar.c" -lm ||
    { echo "test-osos-bar: FAIL (harness does not build)"; exit 1; }
"$tmp/bar" || { echo "test-osos-bar: FAIL"; exit 1; }
echo "test-osos-bar: PASS (White and Black well/thumb caps, empty, full and half, match the bitmaps)"
