/* Classic-style error page at 320x240: the iPod's sky, its dark status bar
 * with the page title, then a white heading and smaller lines under it, like
 * the charging page and the Iridium Wi-Fi / Bluetooth pages. */
#ifndef IRIDIUM_ERROR_RENDER_H
#define IRIDIUM_ERROR_RENDER_H

#include <stdint.h>
#include <string.h>

#include "iridium-charge-render.h"

/* detail is split at newlines (up to 5 lines). */
static inline void ir_error_screen(uint32_t *px, const char *title, const char *heading,
                                   const char *detail)
{
    struct ir_canvas c = { px, IR_CHG_SRC_W, IR_CHG_SRC_H };
    ir_boot_sky(px, IR_CHG_SRC_W, IR_CHG_SRC_H, IR_CHG_SRC_W);
    ir_chg_blit(px, 0, 0, IR_CHG_NOWPLAYING_STATUSBAR_W, IR_CHG_NOWPLAYING_STATUSBAR_H,
                ir_chg_nowplaying_statusbar_rle, sizeof ir_chg_nowplaying_statusbar_rle, 0, 0);
    ir_text_centred(&c, &UI_TITLE, IR_CHG_SRC_W / 2, 15, title, 0xD2D2D2u, 296);
    ir_text_centred(&c, &UI_HEAD, IR_CHG_SRC_W / 2, 104, heading, 0xFFFFFFu, IR_CHG_SRC_W - 24);
    const char *s = detail ? detail : "";
    int y = 132;
    for (int i = 0; i < 5 && *s; i++) {
        char line[64];
        const char *nl = strchr(s, '\n');
        size_t n = nl ? (size_t)(nl - s) : strlen(s);
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, s, n);
        line[n] = '\0';
        ir_text_centred(&c, &UI_SMALL, IR_CHG_SRC_W / 2, y, line, 0xF0F0F0u, IR_CHG_SRC_W - 24);
        y += 18;
        s = nl ? nl + 1 : s + strlen(s);
    }
}

#endif
