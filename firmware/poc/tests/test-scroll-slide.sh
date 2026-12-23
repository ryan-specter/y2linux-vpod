#!/bin/sh
# test-scroll-slide: verify finger-only OSOS scrollbar (Light & Dark bitmaps)
# and measured quadratic ease-out page-slide helpers in iridium-list.h.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/t.c" <<'EOF'
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "podium-ui-font.h"
#include "iridium-osos.h"
#include "iridium-theme.h"
#include "iridium-list.h"

static uint32_t buf[320 * 240], from_buf[320 * 240], to_buf[320 * 240];

static int diff_count(const uint32_t *a, const uint32_t *b)
{
    int n = 0;
    for (int i = 0; i < 320 * 240; i++)
        if (a[i] != b[i]) n++;
    return n;
}

int main(void)
{
    struct ir_canvas c = { buf, 320, 240 };

    /* 1. Scrollbar hidden when finger is off wheel or list fits on one page. */
    for (int dark = 0; dark < 2; dark++) {
        setenv("IRIDIUM_THEME", dark ? "dark" : "light", 1);
        iridium_theme_invalidate();
        uint32_t bg = iridium_theme_current()->ground;
        for (int i = 0; i < 320 * 240; i++) buf[i] = bg;
        ir_wheel_finger_set(0);
        ir_list_scrollbar(&c, 160, 2, 20);
        for (int i = 0; i < 320 * 240; i++) assert(buf[i] == bg);

        ir_list_scrollbar_finger(&c, 160, 0, IR_LIST_ROWS, 1);
        for (int i = 0; i < 320 * 240; i++) assert(buf[i] == bg);

        /* Shown when finger is on wheel and n > IR_LIST_ROWS. */
        ir_wheel_finger_set(1);
        ir_list_scrollbar(&c, 160, 2, 20);
        int changed = 0;
        for (int i = 0; i < 320 * 240; i++) if (buf[i] != bg) changed++;
        assert(changed > 100);
        /* Only right-edge 6 px band (x 153..158) below title bar may change. */
        for (int y = 0; y < 240; y++)
            for (int x = 0; x < 320; x++)
                if (buf[y * 320 + x] != bg)
                    assert(y >= IR_LIST_TOP && x >= 153 && x <= 158);
    }

    /* 2. Page slide curve matches measured osos.bin 160 px positions. */
    static const int want[9] = { 0, 38, 70, 98, 120, 138, 150, 158, 160 };
    for (int i = 0; i <= IR_SLIDE_FRAMES; i++) {
        int q = ir_slide_ease_q16(i, IR_SLIDE_FRAMES);
        int dx = (int)(((long long)160 * q + 32768) >> 16);
        assert(dx == want[i]);
    }
    assert(ir_slide_ease_q16(-10, IR_SLIDE_MS) == 0);
    assert(ir_slide_ease_q16(IR_SLIDE_MS + 50, IR_SLIDE_MS) == 65536);

    /* 3. Composite preserves title bar (y < 20) and right pane (x >= 160). */
    for (int y = 0; y < 240; y++) {
        for (int x = 0; x < 320; x++) {
            buf[y * 320 + x] = 0x112233u;
            from_buf[y * 320 + x] = 0xAA0000u | (uint32_t)x;
            to_buf[y * 320 + x] = 0x00BB00u | (uint32_t)y;
        }
    }
    int q_mid = 65536 / 4; /* dx = 40 */
    ir_slide_composite(&c, from_buf, to_buf, 160, 1, q_mid);
    assert(buf[0] == 0x112233u && buf[19 * 320 + 50] == 0x112233u);
    assert(buf[50 * 320 + 160] == 0x112233u && buf[120 * 320 + 319] == 0x112233u);
    assert(buf[50 * 320 + 0] == (0xAA0000u | 40u));     /* old shifted left by 40 */
    assert(buf[50 * 320 + 119] == (0xAA0000u | 159u));
    assert(buf[50 * 320 + 120] == (0x00BB00u | 50u));   /* new enters from right */
    assert(buf[50 * 320 + 159] == (0x00BB00u | 50u));

    ir_slide_composite(&c, from_buf, to_buf, 160, 0, q_mid);
    assert(buf[50 * 320 + 0] == (0x00BB00u | 50u));     /* new enters from left */
    assert(buf[50 * 320 + 40] == (0xAA0000u | 0u));     /* old shifted right by 40 */
    assert(buf[50 * 320 + 159] == (0xAA0000u | 119u));
    assert(diff_count(from_buf, to_buf) > 0);

    puts("test-scroll-slide: ok");
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$poc" -o "$tmp/t" "$tmp/t.c"
"$tmp/t"
