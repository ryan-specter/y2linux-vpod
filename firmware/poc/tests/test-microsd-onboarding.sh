#!/bin/sh
# Host check for the no-microSD onboarding pages (Insert MicroSD and Please
# Wait): both draw at 320x240 in the iPod sky style; the card glyph is black
# on the orange disc; Please Wait animates with the sync arrows; the Insert
# screen stays static and differs from a plain sky page. Set RENDER_OUT=DIR to
# keep the two PPM frames.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-microsd-onboarding.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/t.c" <<'EOF'
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "iridium-onboarding-render.h"

static uint32_t *frame(int which, int spin)
{
    uint32_t *px = calloc(320 * 240, sizeof *px);
    if (!px) exit(2);
    if (which == 0)
        ir_onboard_no_card_screen(px, 320, 240);
    else
        ir_onboard_please_wait_screen(px, 320, 240, spin);
    return px;
}

static void save(const char *dir, const char *name, const uint32_t *px)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320 * 240; i++) {
        fputc((int)(px[i] >> 16 & 255), f);
        fputc((int)(px[i] >> 8 & 255), f);
        fputc((int)(px[i] & 255), f);
    }
    fclose(f);
}

static int bright(const uint32_t *px, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            uint32_t v = px[y * 320 + x];
            if ((v >> 16 & 255) > 210 && (v >> 8 & 255) > 210 && (v & 255) > 210)
                n++;
        }
    return n;
}

static int dark_on_disc(const uint32_t *px)
{
    int n = 0;
    for (int y = 70; y < 130; y++)
        for (int x = 140; x < 180; x++)
            if ((px[y * 320 + x] & 0xffffu) == 0)
                n++;
    return n;
}

int main(int argc, char **argv)
{
    uint32_t *ins = frame(0, 0), *wait0 = frame(1, 0), *wait1 = frame(1, 1), *wait9 = frame(1, 9);
    uint32_t *sky = calloc(320 * 240, sizeof *sky);
    struct ir_canvas c = { sky, 320, 240 };
    ir_sky_page(&c, "iPod");

    if (!memcmp(ins, sky, 320 * 240 * 4)) return 1;
    if (bright(ins, 30, 175, 290, 214) < 100) return 2;
    if (dark_on_disc(ins) < 80) return 3;
    if (bright(wait0, 30, 175, 290, 195) < 40) return 4;
    if (!memcmp(wait0, wait1, 320 * 240 * 4)) return 5;
    if (memcmp(wait0, wait9, 320 * 240 * 4)) return 6;
    if (!memcmp(ins, wait0, 320 * 240 * 4)) return 7;
    if (argc > 1) {
        save(argv[1], "insert-microsd", ins);
        save(argv[1], "please-wait", wait0);
    }
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$poc" "$tmp/t.c" -o "$tmp/t"
"$tmp/t" ${RENDER_OUT:+"$RENDER_OUT"}
echo "test-microsd-onboarding: PASS"
