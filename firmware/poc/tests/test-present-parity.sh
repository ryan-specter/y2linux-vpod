#!/bin/sh
# test-present-parity: guest frames and Iridium menus present through the same
# scaler. Renders real Iridium menu frames (Light and Dark) and a fine-detail
# frame (1-pixel text edges) with podium-conduit.c, quantises them to the
# 320x240 RGB565 guest format, then checks that the emulator's guest path and
# ir_present_240p (the menus' path) produce byte-identical 480x360 panel
# output with upscaling on and off (native 1:1 centred). Prints median and p95
# per-frame times for both paths over 300 frames.
#
# Runs on the host: in the Mac Docker arm64 containers (vpod-arm:latest,
# vpod-build:latest) cc is aarch64 and __ARM_NEON is defined, so this covers
# the NEON scaler path there; the timings are Mac Docker numbers, not Y2
# numbers.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
mkdir -p "$tmp/state" /data/iridium /data/podium 2>/dev/null || true

# --- real Iridium menu frames from podium-conduit.c ------------------------
cat > "$tmp/render.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main

static void dump320(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6 320 240 255\n");
    for (int i = 0; i < 320 * 240; i++) {
        uint32_t v = ui.back[i];
        fputc((int)(v >> 16 & 0xff), f);
        fputc((int)(v >> 8 & 0xff), f);
        fputc((int)(v & 0xff), f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    (void)argc;
    const char *dir = argv[1];
    struct panel p;
    memset(&p, 0, sizeof p);
    p.fd = -1;
    p.width = 480; p.height = 360; p.bpp = 32; p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    if (!p.mem || ui_open(&p) < 0)
        return 1;
    setenv("IRIDIUM_UPSCALE", "1", 1);
    setenv("IRIDIUM_ENHANCE", "1", 1);
    system_add("iPod", "Classic", "ipod");
    system_add("Rockbox", "Player", "rockbox");
    system_add("Linux", "Desktop", "linux");
    snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", "Iridium");
    struct menu m;
    setenv("IRIDIUM_THEME", "light", 1);
    iridium_theme_invalidate();
    menu_build(&m, SCREEN_HOME, 0);
    menu_render(&p, &m, 0, -1, 0);
    dump320(dir, "light");
    setenv("IRIDIUM_THEME", "dark", 1);
    iridium_theme_invalidate();
    menu_build(&m, SCREEN_HOME, 0);
    menu_render(&p, &m, 1, -1, 0);
    dump320(dir, "dark");
    /* Fine-detail frame: 1-pixel strokes, checker strips, a diagonal and small
     * anti-aliased text edges, drawn with the menu's own rasteriser. */
    setenv("IRIDIUM_THEME", "light", 1);
    iridium_theme_invalidate();
    ui_fill(0, 0, 320, 240, 0xFFFFFF);
    for (int x = 0; x < 320; x += 2)
        ui_fill(x, 0, 1, 34, 0x000000);
    for (int y = 0; y < 34; y += 2)
        ui_fill(0, y, 160, 1, 0x000000);
    ui_text(&UI_SMALL, 8, 70, "Illegal lilt 1:11 tiny text edges iiiilll||", 0x000000, 304);
    ui_text(&UI_ROW, 8, 110, "Iridium Settings 0123456789 light/dark", 0x000000, 304);
    ui_text(&UI_TITLE, 8, 150, "Il|1 1lI O0o 5S 8B", 0x000000, 304);
    for (int i = 0; i < 200; i++)
        ui_fill(10 + i, 190 + (i & 1), 1, 1, 0x000000);
    for (int i = 0; i < 120; i++)
        ui_fill(10 + i, 40 + i / 2, 1, 1, 0x202020);
    ui_fill(0, 218, 320, 1, 0x800000);
    ui_fill(0, 222, 320, 1, 0xFFFFFF);
    dump320(dir, "fine");
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 \
    -I"$poc" -I"$poc/../runner" \
    -o "$tmp/render-menus" "$tmp/render.c" -lm -lpthread ||
    fail "menu frame renderer does not build"
IRIDIUM_STATE_DIR="$tmp/state" "$tmp/render-menus" "$tmp"
for f in light dark fine; do
    [ -s "$tmp/$f.ppm" ] || fail "no $f frame"
done

# --- guest path vs menu path: byte-identical output + frame timings ---------
cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 \
    -I"$poc" -I"$poc/../runner" \
    -o "$tmp/test-present-parity" "$here/test-present-parity.c" \
    "$poc/snapshot_guard.c" "$poc/keep_awake.c" -lm -lpthread ||
    fail "parity harness does not build"
"$tmp/test-present-parity" "$tmp" || fail "present path parity check failed"
echo "test-present-parity: PASS"
