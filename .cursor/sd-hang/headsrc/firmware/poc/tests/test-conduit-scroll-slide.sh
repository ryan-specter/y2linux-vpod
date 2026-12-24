#!/bin/sh
# test-conduit-scroll-slide: verify finger-only OSOS scrollbar and measured
# quad-out menu_slide() integration inside podium-conduit.c (both Light/Dark
# and upscale on/off), printing exact host ms/frame.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/test_cs.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <assert.h>

static int diff_region(const uint32_t *a, const uint32_t *b, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (a[y * IR_UI_W + x] != b[y * IR_UI_W + x])
                n++;
    return n;
}

int main(void)
{
    struct panel p;
    memset(&p, 0, sizeof p);
    p.fd = -1;
    p.width = 480; p.height = 360; p.bpp = 32; p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    assert(p.mem && ui_open(&p) == 0);
    setenv("IRIDIUM_NO_SLIDE_DELAY", "1", 1);

    /* 1. Finger-only OSOS 3-part scrollbar on a 14-row list (Light and Dark) */
    struct menu m;
    memset(&m, 0, sizeof m);
    m.title = "Scroll Test";
    m.split = 0;
    for (int i = 0; i < 14; i++) {
        char lbl[24];
        snprintf(lbl, sizeof lbl, "Item %d", i + 1);
        menu_add(&m, lbl, NULL, ROW_NOTE, 0);
    }
    static uint32_t off_px[IR_UI_W * IR_UI_H], on_px[IR_UI_W * IR_UI_H];
    for (int dark = 0; dark < 2; dark++) {
        setenv("IRIDIUM_THEME", dark ? "dark" : "light", 1);
        iridium_theme_invalidate();
        ir_wheel_finger_set(0);
        menu_draw(&m, 0, -1, 0);
        memcpy(off_px, ui.back, sizeof off_px);
        ir_wheel_finger_set(1);
        menu_draw(&m, 0, -1, 0);
        memcpy(on_px, ui.back, sizeof on_px);
        int edge_diff = diff_region(off_px, on_px, IR_UI_W - 8, IR_LIST_TOP, IR_UI_W, IR_UI_H);
        assert(edge_diff > 50);
        int left_diff = diff_region(off_px, on_px, 0, IR_LIST_TOP, IR_UI_W - 10, IR_UI_H);
        assert(left_diff == 0);
    }
    ir_wheel_finger_set(0);
    setenv("IRIDIUM_THEME", "light", 1);
    iridium_theme_invalidate();

    /* 2. menu_slide() for split<->split (160px) and split<->full (320px), upscale on & off */
    system_add("RepriseOS", "Classic 2.0.5", "reprise");
    system_add("Rockbox 6G", "Classic 4.0", "rockbox:ipod6g");
    snprintf(vpod_name_cache, sizeof vpod_name_cache, "Iridium");
    struct menu m_home, m_set, m_gen;
    menu_build(&m_home, SCREEN_HOME);
    menu_build(&m_set, SCREEN_SETTINGS);
    menu_build(&m_gen, SCREEN_GENERAL);

    static uint32_t from_px[IR_UI_W * IR_UI_H], want_px[IR_UI_W * IR_UI_H];
    for (int up = 1; up >= 0; up--) {
        setenv("IRIDIUM_UPSCALE", up ? "1" : "0", 1);
        setenv("IRIDIUM_ENHANCE", up ? "1" : "0", 1);

        menu_draw(&m_home, 0, -1, 0);
        memcpy(from_px, ui.back, sizeof from_px);
        unsigned f0 = ui_frames;
        menu_slide(&p, from_px, &m_set, 0, m_home.split, 1);
        assert(ui_frames - f0 == IR_SLIDE_FRAMES);
        menu_draw(&m_set, 0, -1, 0);
        memcpy(want_px, ui.back, sizeof want_px);
        /* Reload final frame check by sliding once more and comparing against want_px */
        menu_slide(&p, from_px, &m_set, 0, m_home.split, 1);
        assert(memcmp(ui.back, want_px, sizeof want_px) == 0);
        printf("slide split 160px push upscale=%d: %lld us/frame (%.2f ms/frame)\n",
               up, last_slide_frame_us, (double)last_slide_frame_us / 1000.0);

        menu_draw(&m_set, 0, -1, 0);
        memcpy(from_px, ui.back, sizeof from_px);
        f0 = ui_frames;
        menu_slide(&p, from_px, &m_gen, 0, m_set.split, 1);
        assert(ui_frames - f0 == IR_SLIDE_FRAMES);
        menu_draw(&m_gen, 0, -1, 0);
        memcpy(want_px, ui.back, sizeof want_px);
        menu_slide(&p, from_px, &m_gen, 0, m_set.split, 1);
        assert(memcmp(ui.back, want_px, sizeof want_px) == 0);
        printf("slide full 320px push upscale=%d: %lld us/frame (%.2f ms/frame)\n",
               up, last_slide_frame_us, (double)last_slide_frame_us / 1000.0);

        /* Pop back */
        menu_draw(&m_gen, 0, -1, 0);
        memcpy(from_px, ui.back, sizeof from_px);
        menu_slide(&p, from_px, &m_set, 0, m_gen.split, 0);
        printf("slide full 320px pop upscale=%d: %lld us/frame (%.2f ms/frame)\n",
               up, last_slide_frame_us, (double)last_slide_frame_us / 1000.0);
    }

    printf("test-conduit-scroll-slide: ok\n");
    return 0;
}
EOF

cc -std=gnu99 -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -o "$tmp/test_cs" "$tmp/test_cs.c" -lm -lpthread
"$tmp/test_cs"
