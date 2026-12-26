/*
 * iridium-panel — Interactive Remote VNC status/control screen and panel power
 * helper for the Innioasis Y2 (480x360 XRGB8888 /dev/fb0).
 *
 * When the desktop runs in "remote" (Xvfb + x11vnc) mode, the hardware panel
 * displays connection status and direct exit/switch controls instead of leaving
 * the user trapped on a blanked or non-interactive screen:
 *   - Starts awake for 15 s, then blanks to save power; any key press wakes it.
 *   - Navigation wheel / D-pad move selection; Center activates the selected row:
 *       0: Switch to local screen (writes "mirror" to /data/iridium/vnc-mode and
 *          /run/iridium/panel-action so iridium-desktop restarts on Xorg :0)
 *       1: Return to Iridium menu (writes "menu" to /run/iridium/panel-action)
 *       2: Stop & disable VNC (creates /data/iridium/vnc-off and exits to menu)
 *       3: Sleep display (blanks /dev/fb0 while keeping Xvfb + VNC running)
 *   - Pressing Menu (KEY_BACK / KEY_MENU / KEY_ESC) while awake exits directly
 *     to the Iridium menu.
 *   - Hardware Volume+ / Volume- adjust ALSA Master volume cleanly.
 *
 * Subcommands:
 *   iridium-panel watch [TEXT]    Interactive panel daemon for remote VNC mode
 *   iridium-panel blank           Blank /dev/fb0
 *   iridium-panel unblank         Unblank /dev/fb0
 *   iridium-panel msg TEXT...     Render one themed notice screen cleanly
 *   iridium-panel --preview PATH  Render a 480x360 XRGB8888 frame to PATH (host test)
 *
 * The screen is drawn at 320x240 in the shared OSOS/RepriseOS style
 * (iridium-theme.h, iridium-osos.h, podium-ui-font.h) and presented through
 * iridium-scaler.h, the same scaler, sharpening, contrast and upscale toggle
 * the guest and every other Iridium screen use.
 *
 * Renders directly in-process to /dev/fb0 (no fork() workers, zero zombies)
 * and unblanks /dev/fb0 on every exit path. Does not manage Xorg or Xvfb.
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "iridium-click.h"
#include "iridium-volume.h"
#include "iridium-theme.h"
#include "iridium-osos.h"
#include "iridium-scaler.h"
#include "podium-ui-font.h"
#include "podium-button-glyphs.h"
#include "iridium-list.h"
#include "iridium-sky.h"
#include "iridium-power.h"

#define PANEL_PATH        "/dev/fb0"
#define BLANK_PATH        "/sys/class/graphics/fb0/blank"
#define RUN_DIR           "/run/iridium"
#define PANEL_ACTION      RUN_DIR "/panel-action"
#define IRIDIUM_STATE     "/data/iridium"
#define VNC_MODE_FILE     IRIDIUM_STATE "/vnc-mode"
#define VNC_SIZE_FILE     IRIDIUM_STATE "/vnc-size"
#define VNC_PASS_FILE     IRIDIUM_STATE "/vnc.pass"
#define VNC_OFF_FILE      IRIDIUM_STATE "/vnc-off"
#define AUDIO_ROUTE_FILE  "/data/podium/audio-route"

/* 320x240 Iridium UI geometry: the same 240p grid as the selector, Quick
 * Menu, YouTube Music and every other Iridium screen. */
#define TITLE_H           20
#define ROW_H             28
#define MARGIN            12
#define INFO_Y            TITLE_H
#define INFO_H            42
#define ROWS_Y            (INFO_Y + INFO_H)
#define FOOT_H            24
#define MAX_INPUTS        16

/* Auto-sleep timeout after launch or last key press (ms). */
#define AWAKE_TIMEOUT_MS  15000
/* Transient volume banner lifetime while awake (ms). */
#define VOL_HUD_MS        1500

/* Colours from the shared Light or Dark palette (iridium-theme.h). */
#define C_BACK            (iridium_theme_current()->ground)
#define C_TEXT            (iridium_theme_current()->ink)
#define C_DIM             (iridium_theme_current()->ink_soft)
#define C_SEL_TOP         (iridium_theme_current()->sel_top)
#define C_SEL_BOT         (iridium_theme_current()->sel_bottom)
#define C_ONSEL           (iridium_theme_current()->on_sel)
#define C_ROW_DIV         (iridium_theme_current()->row_div)
#define C_FOOT            (iridium_theme_current()->foot)
#define C_ACCENT          (iridium_theme_current()->accent)
#define C_BAR_INK         (iridium_theme_is_dark() ? 0xE8E8E8u : 0x000000u)

struct panel {
    int fd;
    uint32_t *px;
    uint32_t back[IR_UI_W * IR_UI_H];
    size_t bytes;
    int w, h, stride;
};

struct vnc_info {
    char ip[64];
    char pass[32];
    char size[32];
    int connected;
};

static volatile sig_atomic_t g_quit = 0;
static int g_headphones = 0;

static void on_term(int sig)
{
    (void)sig;
    g_quit = 1;
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

/* Write kernel framebuffer blank state (0 = on, 4 = VESA powerdown). */
static void set_blank(int level)
{
    int fd = open(BLANK_PATH, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    char b[4];
    int n = snprintf(b, sizeof b, "%d", level);
    ssize_t w = write(fd, b, (size_t)n);
    (void)w;
    close(fd);
}

/* Open /dev/fb0 for 32bpp XRGB8888 rendering; returns 0 or -1 on error. */
static int panel_open(struct panel *p)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;

    memset(p, 0, sizeof *p);
    p->fd = open(PANEL_PATH, O_RDWR | O_CLOEXEC);
    if (p->fd < 0) {
        fprintf(stderr, "iridium-panel: %s: %s\n", PANEL_PATH, strerror(errno));
        return -1;
    }
    if (ioctl(p->fd, FBIOGET_VSCREENINFO, &var) < 0 ||
        ioctl(p->fd, FBIOGET_FSCREENINFO, &fix) < 0 ||
        var.bits_per_pixel != 32) {
        close(p->fd);
        p->fd = -1;
        return -1;
    }
    p->w = (int)var.xres;
    p->h = (int)var.yres;
    p->stride = (int)(fix.line_length / 4);
    p->bytes = (size_t)fix.line_length * var.yres;
    p->px = mmap(NULL, p->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, p->fd, 0);
    if (p->px == MAP_FAILED) {
        p->px = NULL;
        close(p->fd);
        p->fd = -1;
        return -1;
    }
    return 0;
}

static void panel_close(struct panel *p)
{
    if (p->px) {
        munmap(p->px, p->bytes);
        p->px = NULL;
    }
    if (p->fd >= 0) {
        close(p->fd);
        p->fd = -1;
    }
}

static struct surface panel_scale_surface;
static uint32_t panel_scale_out[480 * 360];
static uint32_t panel_lock_saved[IR_UI_W * IR_UI_H];

/* Present the 320x240 Iridium picture through the guest's own scaler,
 * sharpening, contrast and upscale toggle (iridium-scaler.h). Hold draws
 * the inherited padlock over the picture; the saved page is restored after. */
static void panel_present(struct panel *p)
{
    struct ir_scale_out o = { panel_scale_out, 480, 360, 480 * 4 };
    int locked = ir_pwr_locked();
    if (locked) {
        memcpy(panel_lock_saved, p->back, sizeof panel_lock_saved);
        struct ir_canvas lock_canvas = { p->back, IR_UI_W, IR_UI_H };
        ir_sky_padlock(&lock_canvas);
    }
    ir_present_240p(&o, p->back, &panel_scale_surface,
                    ir_upscale_setting(), ir_enhance_setting());
    if (locked)
        memcpy(p->back, panel_lock_saved, sizeof panel_lock_saved);
    if (!p->px)
        return;
    int cw = p->w < 480 ? p->w : 480;
    int ch = p->h < 360 ? p->h : 360;
    for (int y = 0; y < ch; y++)
        memcpy(p->px + (size_t)y * (size_t)p->stride,
               panel_scale_out + (size_t)y * 480, (size_t)cw * 4u);
    if (p->fd < 0)
        return;
    struct fb_var_screeninfo var;
    if (ioctl(p->fd, FBIOGET_VSCREENINFO, &var) == 0) {
        var.activate = FB_ACTIVATE_NOW;
        ioctl(p->fd, FBIOPUT_VSCREENINFO, &var);
    }
}

/* ---- Software raster primitives on back[] (matches podium-conduit.c) ---- */

static uint32_t ui_mix(uint32_t a, uint32_t b, unsigned alpha)
{
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned ca = (a >> shift) & 0xffu, cb = (b >> shift) & 0xffu;
        out |= ((ca * (255u - alpha) + cb * alpha + 127u) / 255u) << shift;
    }
    return out;
}

static void ui_fill(struct panel *p, int x, int y, int w, int h, uint32_t rgb)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > IR_UI_W ? IR_UI_W : x + w;
    int y1 = y + h > IR_UI_H ? IR_UI_H : y + h;
    for (int r = y0; r < y1; r++) {
        uint32_t *row = p->back + (size_t)r * IR_UI_W;
        for (int c = x0; c < x1; c++)
            row[c] = rgb;
    }
}

static void ui_vgrad(struct panel *p, int x, int y, int w, int h, uint32_t top, uint32_t bot)
{
    for (int r = 0; r < h; r++)
        ui_fill(p, x, y + r, w, 1, ui_mix(top, bot, h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0u));
}

static void ui_blend(struct panel *p, int x, int y, uint32_t rgb, unsigned alpha)
{
    if (x < 0 || y < 0 || x >= IR_UI_W || y >= IR_UI_H || !alpha)
        return;
    uint32_t *px = &p->back[(size_t)y * IR_UI_W + x];
    *px = ui_mix(*px, rgb, alpha);
}

/* The hardware button a "{BACK}"-style token at *pp names (a UG_ glyph), with
 * *pp moved past it, or -1 with *pp unchanged. The tokens are those of the
 * Iridium menus. */
static int ui_button_token(const char **pp)
{
    static const struct { const char *tag; int glyph; } tokens[] = {
        {"{OK}", UG_OK}, {"{BACK}", UG_BACK}, {"{WHEEL}", UG_WHEEL},
        {"{PREV}", UG_PREV}, {"{NEXT}", UG_NEXT}, {"{PLAY}", UG_PLAY},
    };
    const char *s = *pp;
    if (s[0] != '{')
        return -1;
    for (unsigned i = 0; i < sizeof(tokens) / sizeof(tokens[0]); i++) {
        size_t n = strlen(tokens[i].tag);
        if (!strncmp(s, tokens[i].tag, n)) {
            *pp = s + n;
            return tokens[i].glyph;
        }
    }
    return -1;
}

/* How wide a button glyph is in a line of font f, with its one-pixel gap. */
static int ui_button_w(int glyph, const struct ui_font *f)
{
    const struct ui_btn_glyph *g = &UI_BTN[glyph];
    int h = f->height > 1 ? f->height - 1 : f->height;
    return (g->w * h + g->h / 2) / g->h + 1;
}

/* Draw a button glyph at x on the baseline y, as tall as a letter of f. */
static void ui_button_draw(struct panel *p, int glyph, int x, int y,
                           const struct ui_font *f, uint32_t rgb)
{
    const struct ui_btn_glyph *g = &UI_BTN[glyph];
    int h = f->height > 1 ? f->height - 1 : f->height;
    int w = (g->w * h + g->h / 2) / g->h;
    int top = y - f->ascent + 1;
    for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++) {
            int sx = dx * g->w / w, sy = dy * g->h / h;
            unsigned a = g->data[sy * g->w + sx];
            if (a)
                ui_blend(p, x + dx, top + dy, rgb, a);
        }
}

static int ui_text_width(const struct ui_font *f, const char *s)
{
    int w = 0;
    while (*s) {
        const char *q = s;
        int tok = ui_button_token(&q);
        if (tok >= 0) {
            w += ui_button_w(tok, f);
            s = q;
            continue;
        }
        unsigned char c = (unsigned char)*s++;
        if (c >= 32 && c <= 126)
            w += f->glyphs[c - 32].advance;
    }
    return w;
}

static int ui_text(struct panel *p, const struct ui_font *f, int x, int y,
                   const char *s, uint32_t rgb, int max_w)
{
    if (max_w <= 0)
        return x;
    int end = x + max_w;
    int cut = end;
    if (ui_text_width(f, s) > max_w) {
        int ell = ui_text_width(f, "...");
        if (max_w <= ell)
            return x;               /* no room for text or an ellipsis */
        cut = end - ell;
    }
    while (*s) {
        const char *q = s;
        int tok = ui_button_token(&q);
        if (tok >= 0) {
            int adv = ui_button_w(tok, f);
            if (x + adv > cut) {
                if (cut < end)
                    return ui_text(p, f, x, y, "...", rgb, end - x);
                break;
            }
            ui_button_draw(p, tok, x, y, f, rgb);
            x += adv;
            s = q;
            continue;
        }
        unsigned char c = (unsigned char)*s++;
        if (c < 32 || c > 126) continue;
        const struct ui_glyph *g = &f->glyphs[c - 32];
        if (x + g->advance > cut) {
            if (cut < end)
                return ui_text(p, f, x, y, "...", rgb, end - x);
            break;
        }
        const uint8_t *cov = f->data + g->offset;
        for (int r = 0; r < g->h; r++)
            for (int col = 0; col < g->w; col++)
                ui_blend(p, x + g->left + col, y + g->top + r, rgb, cov[r * g->w + col]);
        x += g->advance;
    }
    return x;
}

/* Hardware button glyph hints (shared with the selector's footer strip). */
static int ui_hint_width(const struct ui_hint *h, int n, int gap)
{
    int w = 0;
    for (int i = 0; i < n; i++)
        w += ui_button_w(h[i].glyph, &UI_SMALL) + 5 + ui_text_width(&UI_SMALL, h[i].label);
    return w + gap * (n > 0 ? n - 1 : 0);
}

/* Draw one centred line of glyph + label prompts in a strip strip_h tall. */
static void ui_hint_row(struct panel *p, const struct ui_hint *h, int n, int y_top, int strip_h,
                        uint32_t rgb)
{
    int gap = 16, total = ui_hint_width(h, n, gap);
    if (total > IR_UI_W - 2 * MARGIN) {
        gap = 8;
        total = ui_hint_width(h, n, gap);
    }
    int x = (IR_UI_W - total) / 2;
    if (x < MARGIN)
        x = MARGIN;
    int baseline = y_top + (strip_h - UI_SMALL.height) / 2 + UI_SMALL.ascent;
    for (int i = 0; i < n; i++) {
        ui_button_draw(p, h[i].glyph, x, baseline, &UI_SMALL, rgb);
        x += ui_button_w(h[i].glyph, &UI_SMALL) + 5;
        int tw = ui_text_width(&UI_SMALL, h[i].label);
        ui_text(p, &UI_SMALL, x, baseline, h[i].label, rgb, tw + 1);
        x += tw + gap;
    }
}

/* ---- Runtime state readers (VNC port state, IP, password, size) ---- */

static void read_one_line(const char *path, char *out, size_t len)
{
    out[0] = '\0';
    FILE *f = fopen(path, "re");
    if (!f) return;
    if (fgets(out, (int)len, f))
        out[strcspn(out, "\r\n")] = '\0';
    fclose(f);
}

/* Check /proc/net/tcp and tcp6 for ESTABLISHED (state 01) on port 5900 (0x170C). */
static int vnc_client_connected(void)
{
    static const char *const paths[] = { "/proc/net/tcp", "/proc/net/tcp6" };
    for (size_t i = 0; i < 2; i++) {
        FILE *f = fopen(paths[i], "re");
        if (!f) continue;
        char line[512];
        while (fgets(line, sizeof line, f)) {
            char laddr[96], raddr[96];
            unsigned st = 0;
            if (sscanf(line, " %*d: %95s %95s %x", laddr, raddr, &st) == 3) {
                char *colon = strrchr(laddr, ':');
                if (colon && strcasecmp(colon + 1, "170C") == 0 && st == 1u) {
                    fclose(f);
                    return 1;
                }
            }
        }
        fclose(f);
    }
    return 0;
}

/* Collect best display IPv4 (prefer non-USB LAN IP over 10.42.0.1 if present). */
static void collect_vnc_info(struct vnc_info *vi, int preview_sample)
{
    memset(vi, 0, sizeof *vi);
    if (preview_sample) {
        snprintf(vi->ip, sizeof vi->ip, "192.168.1.245");
        snprintf(vi->pass, sizeof vi->pass, "IRIDIUM7");
        snprintf(vi->size, sizeof vi->size, "1024x768");
        vi->connected = 1;
        return;
    }

    FILE *fp = popen("ip -4 -o addr show 2>/dev/null | awk '$2 != \"lo\" {sub(\"/.*\",\"\",$4); print $4}'", "r");
    char usb_ip[64] = "";
    if (fp) {
        char buf[64];
        while (fgets(buf, sizeof buf, fp)) {
            buf[strcspn(buf, "\r\n ")] = '\0';
            if (!buf[0]) continue;
            if (strncmp(buf, "10.42.0.", 8) == 0) {
                if (!usb_ip[0]) snprintf(usb_ip, sizeof usb_ip, "%s", buf);
            } else if (!vi->ip[0]) {
                snprintf(vi->ip, sizeof vi->ip, "%s", buf);
            }
        }
        pclose(fp);
    }
    if (!vi->ip[0])
        snprintf(vi->ip, sizeof vi->ip, "%s", usb_ip[0] ? usb_ip : "offline");

    read_one_line(VNC_PASS_FILE, vi->pass, sizeof vi->pass);
    if (!vi->pass[0]) snprintf(vi->pass, sizeof vi->pass, "(none)");

    read_one_line(VNC_SIZE_FILE, vi->size, sizeof vi->size);
    if (!vi->size[0]) snprintf(vi->size, sizeof vi->size, "1024x768");

    vi->connected = vnc_client_connected();
}

/* Sync g_headphones against /data/podium/audio-route and SW_HEADPHONE_INSERT. */
static void refresh_headphones(int *fds, int n_fds)
{
    char line[64] = "";
    read_one_line(AUDIO_ROUTE_FILE, line, sizeof line);
    if (strcmp(line, "speaker") == 0) { g_headphones = 0; return; }
    if (strcmp(line, "headphones") == 0) { g_headphones = 1; return; }

    unsigned long sw[(SW_MAX + 8 * sizeof(long)) / (8 * sizeof(long))];
    for (int i = 0; i < n_fds; i++) {
        memset(sw, 0, sizeof sw);
        if (ioctl(fds[i], EVIOCGSW(sizeof sw), sw) >= 0) {
            if ((sw[SW_HEADPHONE_INSERT / (8 * sizeof(long))] >>
                 (SW_HEADPHONE_INSERT % (8 * sizeof(long)))) & 1UL) {
                g_headphones = 1;
                return;
            }
        }
    }
    g_headphones = 0;
}

/* ---- Rendering ---- */

static const struct {
    const char *label;
    const char *value;
    int chevron;
} PANEL_ROWS[] = {
    { "Switch to local screen", "480x360",     1 },
    { "Return to Iridium menu", "End session", 1 },
    { "Stop & disable VNC",     "Turn off",    1 },
    { "Sleep display",          "Keep VNC on", 0 },
};
#define N_PANEL_ROWS 4

/* Fill the picture with the theme ground and draw the OSOS title bar:
 * StatusBarWhite gradient (or Classic Dark tint), title at left and the
 * OSOS battery gauge at right, as on every other Iridium screen. */
static void panel_frame(struct panel *p, const char *title)
{
    ui_fill(p, 0, 0, IR_UI_W, IR_UI_H, C_BACK);
    ir_osos_titlebar(p->back, IR_UI_W, TITLE_H, iridium_theme_is_dark());
    ui_text(p, &UI_TITLE, MARGIN, 14, title, C_BAR_INK, IR_UI_W - 2 * MARGIN - 60);
    int pct, mark;
    ir_osos_battery_state(&pct, &mark);
    ir_osos_battery(p->back, IR_UI_W, TITLE_H, IR_UI_W - MARGIN,
                    iridium_theme_is_dark(), pct, mark);
}

/* One info line: the left label keeps its space and the value is right-aligned
 * when it fits, or clipped (with an ellipsis) beside the label when it does
 * not, so a long password or IP never hides the label. */
static void ui_pair(struct panel *p, int y, const char *left, const char *right, uint32_t rgb)
{
    int max = IR_UI_W - 2 * MARGIN;
    int lw = ui_text_width(&UI_SMALL, left);
    if (lw > max)
        lw = max;
    ui_text(p, &UI_SMALL, MARGIN, y, left, rgb, lw + 2);
    int rx = MARGIN + lw + 12;
    int rw = IR_UI_W - MARGIN - rx;
    if (rw <= 0)
        return;
    int tw = ui_text_width(&UI_SMALL, right);
    if (tw <= rw)
        ui_text(p, &UI_SMALL, IR_UI_W - MARGIN - tw, y, right, rgb, tw + 2);
    else
        ui_text(p, &UI_SMALL, rx, y, right, rgb, rw);
}

static void render_watch_frame(struct panel *p, const struct vnc_info *vi,
                               int sel, int vol_pct, long long vol_until, long long now)
{
    panel_frame(p, "Remote VNC");

    /* Live client state, right-aligned in the title bar before the battery. */
    const char *badge = vi->connected ? "Connected" : "Waiting";
    int bw = ui_text_width(&UI_SMALL, badge);
    int badge_x = IR_UI_W - MARGIN - IR_OSOS_BATT_W - 8 - bw;
    if (badge_x < MARGIN)
        badge_x = MARGIN;
    ui_text(p, &UI_SMALL, badge_x, 14, badge, C_BAR_INK, bw + 2);

    /* Info strip: VNC address and password, screen size and AI endpoint. */
    char left1[80], right1[48], left2[48], right2[80];
    snprintf(left1, sizeof left1, "VNC  %s:5900", vi->ip);
    snprintf(right1, sizeof right1, "Pass: %s", vi->pass);
    int y1 = INFO_Y + 16;
    ui_pair(p, y1, left1, right1, C_TEXT);

    snprintf(left2, sizeof left2, "Screen: %s", vi->size);
    if (strcmp(vi->ip, "offline") == 0)
        snprintf(right2, sizeof right2, "AI: port 7420");
    else
        snprintf(right2, sizeof right2, "AI: http://%s:7420", vi->ip);
    int y2 = INFO_Y + 33;
    ui_pair(p, y2, left2, right2, C_DIM);
    ui_fill(p, 0, INFO_Y + INFO_H - 1, IR_UI_W, 1, C_ROW_DIV);

    /* 4 interactive action rows. */
    for (int i = 0; i < N_PANEL_ROWS; i++) {
        int y = ROWS_Y + i * ROW_H;
        int on = (i == sel);
        if (on)
            ui_vgrad(p, 0, y, IR_UI_W, ROW_H, C_SEL_TOP, C_SEL_BOT);
        int right = IR_UI_W - MARGIN;
        if (PANEL_ROWS[i].chevron && on) {      /* the selected row only, as on the iPod */
            ir_osos_chevron(p->back, IR_UI_W, IR_UI_H, right - 9, y + (ROW_H - IR_CHEVRON_H) / 2,
                            C_ONSEL);
            right -= 20;
        }
        int vw = ui_text_width(&UI_SMALL, PANEL_ROWS[i].value);
        ui_text(p, &UI_SMALL, right - vw, y + 18, PANEL_ROWS[i].value,
                on ? C_ONSEL : C_ACCENT, vw + 2);
        right -= vw + 10;
        ui_text(p, &UI_ROW, MARGIN, y + 20, PANEL_ROWS[i].label,
                on ? C_ONSEL : C_TEXT, right - MARGIN);
    }

    /* Optional transient volume readout above the footer. */
    if (vol_pct >= 0 && now < vol_until) {
        char vbuf[48];
        snprintf(vbuf, sizeof vbuf, "%s volume  %d%%",
                 g_headphones ? "Headphone" : "Speaker", vol_pct);
        ui_text(p, &UI_SMALL, MARGIN, 196, vbuf, C_TEXT, 180);
        ir_osos_bar(p->back, IR_UI_W, IR_UI_H, 204, 184, IR_UI_W - MARGIN - 204, 12,
                    vol_pct, iridium_theme_is_dark());
    }

    /* Footer strip with the shared hardware button glyphs. */
    static const struct ui_hint hints[] = {{UG_WHEEL, "Choose"}, {UG_OK, "Select"}, {UG_BACK, "Exit"}};
    int fy = IR_UI_H - FOOT_H;
    ui_fill(p, 0, fy, IR_UI_W, 1, C_ROW_DIV);
    ui_fill(p, 0, fy + 1, IR_UI_W, FOOT_H - 1, C_FOOT);
    ui_hint_row(p, hints, 3, fy + 1, FOOT_H - 1, C_DIM);
}

static void render_msg_frame(struct panel *p, const char *line)
{
    panel_frame(p, "Iridium");
    int max = IR_UI_W - 2 * MARGIN;
    int cy = (TITLE_H + IR_UI_H) / 2;    /* centre below the title bar */
    int w1 = ui_text_width(&UI_ROW, line);
    int x1 = w1 < max ? (IR_UI_W - w1) / 2 : MARGIN;
    ui_text(p, &UI_ROW, x1, cy - 12, line, C_TEXT, max);
    const char *sub = "Press {BACK} to return to Iridium";
    int w2 = ui_text_width(&UI_SMALL, sub);
    int x2 = w2 < max ? (IR_UI_W - w2) / 2 : MARGIN;
    ui_text(p, &UI_SMALL, x2, cy + 24, sub, C_DIM, max);
}

/* Write action ("mirror" or "menu") atomically for iridium-desktop to consume. */
static void write_action(const char *action)
{
    mkdir(RUN_DIR, 0755);
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.new", PANEL_ACTION);
    FILE *f = fopen(tmp, "we");
    if (!f) return;
    fprintf(f, "%s\n", action);
    fclose(f);
    rename(tmp, PANEL_ACTION);
}

/* Open any newly appeared /dev/input/event* devices carrying EV_KEY (skipping
 * existing open devices by inode and skipping our own "Iridium" uinput nodes). */
static void scan_panel_inputs(int *fds, char names[][64], ino_t *inos,
                              unsigned char released[][KEY_MAX / 8 + 1], int *n_fds)
{
    DIR *d = opendir("/dev/input");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && *n_fds < MAX_INPUTS) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        char path[300];
        snprintf(path, sizeof path, "/dev/input/%s", de->d_name);
        struct stat st;
        if (stat(path, &st) < 0) continue;
        int dup = 0;
        for (int i = 0; i < *n_fds; i++)
            if (inos[i] == st.st_ino) { dup = 1; break; }
        if (dup) continue;

        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        char name[64] = "";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (strstr(name, "Iridium") || strcmp(name, "regulator-haptic") == 0) {
            close(fd);
            continue;
        }
        unsigned long evbits[2] = {0};
        if (ioctl(fd, EVIOCGBIT(0, sizeof evbits), evbits) < 0 || !(evbits[0] & (1UL << EV_KEY))) {
            close(fd);
            continue;
        }
        ioctl(fd, EVIOCGRAB, 1);
        int idx = *n_fds;
        fds[idx] = fd;
        inos[idx] = st.st_ino;
        snprintf(names[idx], 64, "%s", name);
        memset(released[idx], 0, KEY_MAX / 8 + 1);
        (*n_fds)++;
    }
    closedir(d);
}

static int watch_mode(void)
{
    struct panel *p = calloc(1, sizeof *p);
    if (!p) return 1;
    if (panel_open(p) < 0) {
        free(p);
        return 1;
    }

    int fds[MAX_INPUTS];
    ino_t inos[MAX_INPUTS];
    char names[MAX_INPUTS][64];
    unsigned char released[MAX_INPUTS][KEY_MAX / 8 + 1];
    int n_fds = 0;
    scan_panel_inputs(fds, names, inos, released, &n_fds);
    refresh_headphones(fds, n_fds);
    click_init();

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    int sel = 0;
    int blanked = 0;
    int lock_prev = -1;
    int dirty = 1;
    int vol_pct = -1;
    long long now = now_ms();
    long long vol_until = 0;
    long long last_refresh = 0;
    long long last_scan = now;

    set_blank(0);
    ir_pwr_host_enter();
    struct vnc_info vi;
    collect_vnc_info(&vi, 0);

    while (!g_quit) {
        now = now_ms();
        ir_pwr_host_tick();
        if (ir_pwr_host_dark() != blanked) {
            blanked = ir_pwr_host_dark();
            set_blank(blanked ? 4 : 0);
            if (!blanked) dirty = 1;
        }
        if (ir_pwr_locked() != lock_prev) {
            lock_prev = ir_pwr_locked();
            if (!blanked) dirty = 1;
        }
        if (now - last_scan >= 1000) {
            int before = n_fds;
            scan_panel_inputs(fds, names, inos, released, &n_fds);
            if (n_fds != before)
                refresh_headphones(fds, n_fds);
            last_scan = now;
        }
        if (!blanked && now - last_refresh >= 2000) {
            int prev_conn = vi.connected;
            collect_vnc_info(&vi, 0);
            if (vi.connected != prev_conn || last_refresh == 0)
                dirty = 1;
            last_refresh = now;
        }
        if (!blanked && dirty) {
            render_watch_frame(p, &vi, sel, vol_pct, vol_until, now);
            panel_present(p);
            dirty = 0;
        }

        struct pollfd pfds[MAX_INPUTS];
        for (int i = 0; i < n_fds; i++) {
            pfds[i].fd = fds[i];
            pfds[i].events = POLLIN;
            pfds[i].revents = 0;
        }
        int pr = n_fds > 0 ? poll(pfds, (nfds_t)n_fds, blanked ? 1000 : 250) : (usleep(250000), 0);
        if (pr <= 0)
            continue;

        for (int i = 0; i < n_fds && !g_quit; i++) {
            if (!(pfds[i].revents & POLLIN)) continue;
            struct input_event ev[32];
            ssize_t r;
            while ((r = read(fds[i], ev, sizeof ev)) > 0) {
                for (ssize_t k = 0; k + (ssize_t)sizeof ev[0] <= r; k += (ssize_t)sizeof ev[0]) {
                    const struct input_event *e = &ev[k / (ssize_t)sizeof ev[0]];
                    if (e->type == EV_SW && e->code == SW_HEADPHONE_INSERT) {
                        refresh_headphones(fds, n_fds);
                        continue;
                    }
                    if (e->type != EV_KEY || e->code >= KEY_MAX)
                        continue;
                    if (e->value == 0) {
                        released[i][e->code / 8] |= (unsigned char)(1u << (e->code % 8));
                        continue;
                    }
                    int wheel = (e->code == KEY_UP || e->code == KEY_DOWN ||
                                 e->code == KEY_PAGEUP || e->code == KEY_PAGEDOWN);
                    int vol = (e->code == KEY_VOLUMEUP || e->code == KEY_VOLUMEDOWN);
                    int released_ok = (released[i][e->code / 8] & (1u << (e->code % 8))) != 0;
                    int testpad = strcmp(names[i], "y2-testkeys") == 0;
                    int take = wheel ? (e->value == 1 || e->value == 2)
                             : vol   ? (e->value == 1 || e->value == 2)
                                     : (e->value == 1 && (released_ok || testpad));
                    if (!take) continue;

                    now = now_ms();
                    if (e->code == KEY_POWER) {
                        if (e->value == 1) {
                            ir_pwr_host_power_press();
                            if (!ir_pwr_host_dark() && blanked) {
                                blanked = 0;
                                set_blank(0);
                            }
                            dirty = 1;
                        }
                        continue;
                    }
                    if (ir_pwr_locked()) {
                        if (e->value == 1) {
                            ir_pwr_host_activity();
                            dirty = 1;
                        }
                        continue;
                    }
                    if (e->code != KEY_POWER)
                        click();

                    /* Hardware volume buttons adjust ALSA even while asleep. */
                    if (vol) {
                        ir_pwr_host_activity();
                        vol_pct = iridium_vol_step(e->code == KEY_VOLUMEUP ? 1 : -1, g_headphones);
                        vol_until = now + VOL_HUD_MS;
                        if (blanked) {
                            blanked = 0;
                            set_blank(0);
                        }
                        dirty = 1;
                        continue;
                    }

                    /* First press while dark only wakes the panel; never triggers an action. */
                    if (blanked) {
                        ir_pwr_host_activity();
                        blanked = 0;
                        set_blank(0);
                        collect_vnc_info(&vi, 0);
                        last_refresh = now;
                        dirty = 1;
                        continue;
                    }

                    ir_pwr_host_activity();
                    if (e->code == KEY_UP || e->code == KEY_PAGEUP || e->code == KEY_LEFT) {
                        sel = (sel + N_PANEL_ROWS - 1) % N_PANEL_ROWS;
                        dirty = 1;
                    } else if (e->code == KEY_DOWN || e->code == KEY_PAGEDOWN || e->code == KEY_RIGHT) {
                        sel = (sel + 1) % N_PANEL_ROWS;
                        dirty = 1;
                    } else if (e->code == KEY_BACK || e->code == KEY_MENU || e->code == KEY_ESC) {
                        write_action("menu");
                        g_quit = 1;
                        break;
                    } else if (e->code == KEY_ENTER) {
                        if (sel == 0) {
                            mkdir(IRIDIUM_STATE, 0755);
                            FILE *vf = fopen(VNC_MODE_FILE, "we");
                            if (vf) { fputs("mirror\n", vf); fclose(vf); }
                            write_action("mirror");
                            g_quit = 1;
                            break;
                        } else if (sel == 1) {
                            write_action("menu");
                            g_quit = 1;
                            break;
                        } else if (sel == 2) {
                            mkdir(IRIDIUM_STATE, 0755);
                            int off_fd = open(VNC_OFF_FILE, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
                            if (off_fd >= 0) close(off_fd);
                            write_action("menu");
                            g_quit = 1;
                            break;
                        } else if (sel == 3) {
                            blanked = 1;
                            set_blank(4);
                        }
                    }
                }
            }
        }
    }

    for (int i = 0; i < n_fds; i++) {
        ioctl(fds[i], EVIOCGRAB, 0);
        close(fds[i]);
    }
    ir_pwr_host_enter();
    set_blank(0);                           /* never leave panel blanked when handing back */
    panel_close(p);
    free(p);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: iridium-panel watch|blank|unblank|msg TEXT...|--preview PATH\n");
        return 2;
    }
    if (strcmp(argv[1], "blank") == 0) {
        set_blank(4);
        return 0;
    }
    if (strcmp(argv[1], "unblank") == 0) {
        set_blank(0);
        return 0;
    }
    if (strcmp(argv[1], "watch") == 0)
        return watch_mode();

    if (strcmp(argv[1], "--preview") == 0 && argc >= 3) {
        struct panel *p = calloc(1, sizeof *p);
        if (!p) return 1;
        p->fd = -1;
        struct vnc_info vi;
        collect_vnc_info(&vi, 1);
        render_watch_frame(p, &vi, 0, 68, 2000, 1000);
        panel_present(p);               /* scale through the shared scaler */
        FILE *f = fopen(argv[2], "wb");
        if (!f) { free(p); return 1; }
        /* Emit BGRA byte order matching ffmpeg -pix_fmt bgra (little-endian XRGB). */
        size_t n = fwrite(panel_scale_out, 4, 480 * 360, f);
        fclose(f);
        free(p);
        return n == 480 * 360 ? 0 : 1;
    }

    if (strcmp(argv[1], "msg") == 0 && argc >= 3) {
        char line[128];
        size_t n = 0;
        line[0] = '\0';
        for (int i = 2; i < argc && n < sizeof line - 1; i++) {
            int k = snprintf(line + n, sizeof line - n, "%s%s", i > 2 ? " " : "", argv[i]);
            if (k < 0) break;
            n += (size_t)k;
        }
        struct panel *p = calloc(1, sizeof *p);
        if (!p) return 1;
        if (panel_open(p) < 0) { free(p); return 1; }
        set_blank(0);
        usleep(80000);
        render_msg_frame(p, line);
        panel_present(p);
        panel_close(p);
        free(p);
        return 0;
    }

    fprintf(stderr, "usage: iridium-panel watch|blank|unblank|msg TEXT...|--preview PATH\n");
    return 2;
}
