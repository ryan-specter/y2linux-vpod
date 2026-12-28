/*
 * iridium-y2-settings - desktop Y2 Control Center for Audio, Bluetooth, Wi-Fi,
 * USB, Video playback, Rockbox fork selection, VNC mode, Music Library sync
 * and Dev switches.
 *
 * Runs unprivileged in LXDE/X11 over iridium-x11.h (zero GTK/Python deps) and
 * sends allowlisted requests to root iridium-ctld via /usr/bin/iridium-ctl
 * (/run/iridium/ctl.sock).
 *
 * Usage: iridium-y2-settings [audio|bluetooth|wifi|usb|video|dev] [--render-ppm FILE]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "iridium-x11.h"
#include "podium-button-glyphs.h"

#define WIN_W 440
#define WIN_H 308
#define MAX_LIST 24
#define MAX_ACTS 32

enum tab_id { TAB_AUDIO = 0, TAB_BT = 1, TAB_WIFI = 2, TAB_USB = 3, TAB_VIDEO = 4, TAB_DEV = 5 };

struct bt_entry { char addr[24], flags[16], name[96]; };
struct wifi_entry { char sig[16], sec[8], ssid[96]; };
struct wl_entry { char id[64], kind[24], name[96]; };

struct act_box {
    struct ix_rect r;
    int kind;
    int idx;
};

enum {
    ACT_TAB = 1,
    ACT_VOL_DN, ACT_VOL_UP, ACT_VOL_MUTE,
    ACT_ROUTE_AUTO, ACT_ROUTE_SPK, ACT_ROUTE_HP,
    ACT_WL_SCAN, ACT_WL_STOP, ACT_WL_START,
    ACT_BT_PWR, ACT_BT_SCAN, ACT_BT_CONN, ACT_BT_DISC, ACT_BT_FORGET,
    ACT_WIFI_PWR, ACT_WIFI_SCAN, ACT_WIFI_CONN, ACT_WIFI_BOX,
    ACT_USB_MTP, ACT_USB_IPOD, ACT_USB_DISK,
        ACT_RB_SELECT, ACT_LIB_SYNC, ACT_VNC_MODE, ACT_UPSCALE, ACT_GPU, ACT_RAM,
    ACT_VIDEO_ALT
};

static struct {
    enum tab_id tab;
    int vol, muted, bri, bri_max;
    char audio[128];
    char wl_state[128];
    char bt_pwr[16], bt_dev[96];
    char wifi_state[32], wifi_ssid[96], wifi_ip[48];
    char wifi_pass[64];
    int wifi_pass_focus;
    char rb_active[64];
    char usb_mode[24];
    char vnc_mode[24];
    int upscale, gpu, ram;
    int video_alt;
    char status_msg[160];

    struct bt_entry bts[MAX_LIST];
    int n_bt;
    struct wifi_entry wifis[MAX_LIST];
    int n_wifi, sel_wifi;
    struct wl_entry wls[MAX_LIST];
    int n_wl;
    char forks[8][48];
    int n_forks;

    int scroll;
    struct act_box acts[MAX_ACTS];
    int n_acts;
} st;

/* Width and draw for one solar button glyph in UI_SMALL hints, baseline-aligned. */
static int ix_glyph_w(int which, int h)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    return (g->w * h + g->h / 2) / g->h;
}

static void ix_glyph_draw(struct ix_app *a, int which, int x, int baseline, int h, uint32_t rgb)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    int w = ix_glyph_w(which, h), top = baseline - 11;
    for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++) {
            unsigned alpha = g->data[(dy * g->h / h) * g->w + dx * g->w / w];
            if (alpha >= 8)
                ix_blend(a, x + dx, top + dy, rgb, alpha);
        }
}

/* Run /usr/bin/iridium-ctl synchronously with up to 5 args; captures stdout. */
static int run_ctl(char *out, size_t sz, const char *a, const char *b,
                   const char *c, const char *d, const char *e)
{
    int p[2];
    out[0] = 0;
    if (pipe(p) < 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], STDOUT_FILENO);
        dup2(p[1], STDERR_FILENO);
        close(p[0]); close(p[1]);
        const char *ctl = access("/usr/bin/iridium-ctl", X_OK) == 0 ? "/usr/bin/iridium-ctl" : "iridium-ctl";
        execlp(ctl, ctl, a, b, c, d, e, (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    size_t len = 0;
    while (len + 1 < sz) {
        ssize_t n = read(p[0], out + len, sz - 1 - len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        len += (size_t)n;
    }
    out[len] = 0;
    close(p[0]);
    int ws = 0;
    while (waitpid(pid, &ws, 0) < 0 && errno == EINTR) ;
    return (WIFEXITED(ws) && WEXITSTATUS(ws) == 0) ? 0 : -1;
}

static int split_tabs(char *s, char **f, int max)
{
    int n = 0;
    s[strcspn(s, "\r\n")] = 0;
    while (n < max) {
        f[n++] = s;
        char *t = strchr(s, '\t');
        if (!t) break;
        *t = 0;
        s = t + 1;
    }
    return n;
}

static void refresh_status(void)
{
    char buf[4096];
    if (run_ctl(buf, sizeof(buf), "status", NULL, NULL, NULL, NULL) != 0) {
        snprintf(st.status_msg, sizeof(st.status_msg), "Host control daemon offline");
        return;
    }
    for (char *p = buf; p && *p; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl++ = 0;
        char *f[4] = { 0 };
        int nf = split_tabs(p, f, 4);
        if (nf >= 2) {
            if (!strcmp(f[0], "volume")) st.vol = atoi(f[1]);
            else if (!strcmp(f[0], "muted")) st.muted = atoi(f[1]);
            else if (!strcmp(f[0], "brightness")) st.bri = atoi(f[1]);
            else if (!strcmp(f[0], "brightness_max")) st.bri_max = atoi(f[1]);
            else if (!strcmp(f[0], "audio")) snprintf(st.audio, sizeof(st.audio), "%s", f[1]);
            else if (!strcmp(f[0], "bt")) {
                snprintf(st.bt_pwr, sizeof(st.bt_pwr), "%s", f[1]);
                if (nf >= 3) snprintf(st.bt_dev, sizeof(st.bt_dev), "%s", f[2]);
            } else if (!strcmp(f[0], "wifi")) {
                snprintf(st.wifi_state, sizeof(st.wifi_state), "%s", f[1]);
                snprintf(st.wifi_ssid, sizeof(st.wifi_ssid), "%s", nf >= 3 ? f[2] : "");
                snprintf(st.wifi_ip, sizeof(st.wifi_ip), "%s", nf >= 4 ? f[3] : "");
            } else if (!strcmp(f[0], "usb_rb")) snprintf(st.rb_active, sizeof(st.rb_active), "%.63s", f[1]);
            else if (!strcmp(f[0], "usb_mode")) snprintf(st.usb_mode, sizeof(st.usb_mode), "%.23s", f[1]);
            else if (!strcmp(f[0], "vnc_mode")) snprintf(st.vnc_mode, sizeof(st.vnc_mode), "%.23s", f[1]);
            else if (!strcmp(f[0], "upscale")) st.upscale = atoi(f[1]) ? 1 : 0;
            else if (!strcmp(f[0], "gpu")) st.gpu = atoi(f[1]) ? 1 : 0;
            else if (!strcmp(f[0], "ram")) st.ram = atoi(f[1]) ? 1 : 0;
            else if (!strcmp(f[0], "video_alt")) st.video_alt = atoi(f[1]) ? 1 : 0;
        }
        p = nl;
    }
}

static void refresh_bt_list(void)
{
    char buf[4096];
    st.n_bt = 0;
    if (run_ctl(buf, sizeof(buf), "bt", "devices", NULL, NULL, NULL) != 0) return;
    for (char *p = buf; p && *p && st.n_bt < MAX_LIST; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl++ = 0;
        char *f[4] = { 0 };
        if (split_tabs(p, f, 4) >= 4 && strlen(f[0]) == 17) {
            struct bt_entry *b = &st.bts[st.n_bt++];
            snprintf(b->addr, sizeof(b->addr), "%s", f[0]);
            snprintf(b->flags, sizeof(b->flags), "%s", f[1]);
            snprintf(b->name, sizeof(b->name), "%s", f[3]);
        }
        p = nl;
    }
}

static void refresh_wireless_list(int discover)
{
    char buf[4096];
    st.n_wl = 0;
    if (run_ctl(buf, sizeof(buf), "audio", "wireless-state", NULL, NULL, NULL) == 0)
        snprintf(st.wl_state, sizeof(st.wl_state), "%.127s", buf);
    if (run_ctl(buf, sizeof(buf), "audio", discover ? "wireless-list" : "wireless-cached",
                NULL, NULL, NULL) != 0)
        return;
    for (char *p = buf; p && *p && st.n_wl < MAX_LIST; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl++ = 0;
        char *f[4] = { 0 };
        if (split_tabs(p, f, 4) >= 3 && f[0][0]) {
            struct wl_entry *w = &st.wls[st.n_wl++];
            snprintf(w->id, sizeof(w->id), "%s", f[0]);
            snprintf(w->kind, sizeof(w->kind), "%s", f[1]);
            snprintf(w->name, sizeof(w->name), "%s", f[2]);
        }
        p = nl;
    }
}

static void refresh_usb_forks(void)
{
    char buf[1024];
    st.n_forks = 0;
    if (run_ctl(buf, sizeof(buf), "usb", "list", NULL, NULL, NULL) == 0) {
        for (char *p = buf; p && *p && st.n_forks < 8; ) {
            char *nl = strchr(p, '\n');
            if (nl) *nl++ = 0;
            p[strcspn(p, "\r\t ")] = 0;
            if (p[0] && strncmp(p, "error", 5) != 0)
                snprintf(st.forks[st.n_forks++], 48, "%.47s", p);
            p = nl;
        }
    }
    if (st.n_forks == 0) {
        snprintf(st.forks[0], 48, "default");
        snprintf(st.forks[1], 48, "podbox");
        snprintf(st.forks[2], 48, "rockpod");
        st.n_forks = 3;
    }
}

static void add_act(int x, int y, int w, int h, int kind, int idx)
{
    if (st.n_acts >= MAX_ACTS) return;
    st.acts[st.n_acts++] = (struct act_box){ { x, y, w, h }, kind, idx };
}

static void render_ui(struct ix_app *a)
{
    st.n_acts = 0;
    ix_fill(a, 0, 0, a->w, a->h, IX_BG);

    /* Top tab bar: size each tab to its label. Six tabs (Video is the new
     * one) still fit the 440 px window with a slightly tighter pad. */
    static const char *const tabs[] = { "Audio", "Bluetooth", "Wi-Fi", "Y2 & USB", "Video", "Dev/Debug" };
    enum { NTABS = (int)(sizeof tabs / sizeof tabs[0]) };
    int tab_w[NTABS], tab_total = 0;
    for (int i = 0; i < NTABS; i++) {
        tab_w[i] = ix_text_w(&UI_SMALL, tabs[i]) + 10;
        tab_total += tab_w[i];
    }
    int tx = 12 + (a->w - 24 - (tab_total + (NTABS - 1) * 4)) / 2;
    for (int i = 0; i < NTABS; i++) {
        struct ix_rect r = { tx, 10, tab_w[i], 28 };
        ix_btn(a, r, tabs[i], 0, (int)st.tab == i);
        add_act(r.x, r.y, r.w, r.h, ACT_TAB, i);
        tx += tab_w[i] + 4;
    }

    int cy = 48;
    if (st.tab == TAB_AUDIO) {
        ix_box(a, 12, cy, a->w - 24, 62, IX_CARD, IX_BORDER);
        char vl[48];
        snprintf(vl, sizeof(vl), "Volume: %d%%%s", st.vol, st.muted ? " (Muted)" : "");
        ix_text(a, &UI_ROW, 24, cy + 25, vl, IX_TEXT, 220);
        /* Bar + controls */
        ix_fill(a, 24, cy + 38, 220, 10, IX_BTN);
        ix_fill(a, 24, cy + 38, (st.vol * 220) / 100, 10, IX_ACCENT);
        struct ix_rect bdn = { 260, cy + 16, 44, 30 }, bup = { 310, cy + 16, 44, 30 }, bmt = { 360, cy + 16, 56, 30 };
        ix_btn(a, bdn, "-5%", 0, 0); add_act(bdn.x, bdn.y, bdn.w, bdn.h, ACT_VOL_DN, 0);
        ix_btn(a, bup, "+5%", 0, 0); add_act(bup.x, bup.y, bup.w, bup.h, ACT_VOL_UP, 0);
        ix_btn(a, bmt, st.muted ? "Unmute" : "Mute", 0, st.muted); add_act(bmt.x, bmt.y, bmt.w, bmt.h, ACT_VOL_MUTE, 0);

        cy += 70;
        ix_box(a, 12, cy, a->w - 24, 62, IX_CARD, IX_BORDER);
        char rl[140];
        snprintf(rl, sizeof(rl), "Output: %s", st.audio[0] ? st.audio : "Auto (Jack/Speaker)");
        ix_text(a, &UI_SMALL, 24, cy + 20, rl, IX_DIM, a->w - 48);
        struct ix_rect r1 = { 24, cy + 28, 120, 26 }, r2 = { 150, cy + 28, 120, 26 }, r3 = { 276, cy + 28, 136, 26 };
        int is_spk = !strcmp(st.audio, "speaker"), is_hp = !strcmp(st.audio, "headphones");
        ix_btn(a, r1, "Auto / BT", 0, !is_spk && !is_hp); add_act(r1.x, r1.y, r1.w, r1.h, ACT_ROUTE_AUTO, 0);
        ix_btn(a, r2, "Speaker", 0, is_spk); add_act(r2.x, r2.y, r2.w, r2.h, ACT_ROUTE_SPK, 0);
        ix_btn(a, r3, "Headphones", 0, is_hp); add_act(r3.x, r3.y, r3.w, r3.h, ACT_ROUTE_HP, 0);

        cy += 70;
        ix_box(a, 12, cy, a->w - 24, 92, IX_CARD, IX_BORDER);
        ix_text(a, &UI_SMALL, 24, cy + 20, "Wireless audio (Cast / AirPlay / DLNA):", IX_TEXT, 260);
        struct ix_rect wsc = { 296, cy + 6, 62, 24 }, wst = { 362, cy + 6, 56, 24 };
        ix_btn(a, wsc, "Scan", 1, 0); add_act(wsc.x, wsc.y, wsc.w, wsc.h, ACT_WL_SCAN, 0);
        ix_btn(a, wst, "Stop", 0, 0); add_act(wst.x, wst.y, wst.w, wst.h, ACT_WL_STOP, 0);
        for (int i = 0; i < 2; i++) {
            int idx = st.scroll + i;
            if (idx >= st.n_wl) break;
            int ry = cy + 34 + i * 26;
            char row[140];
            snprintf(row, sizeof(row), "%s (%s)", st.wls[idx].name, st.wls[idx].kind);
            ix_text(a, &UI_SMALL, 24, ry + 18, row, IX_TEXT, 290);
            struct ix_rect bgo = { 334, ry + 1, 82, 22 };
            ix_btn(a, bgo, "Send", 0, 0);
            add_act(bgo.x, bgo.y, bgo.w, bgo.h, ACT_WL_START, idx);
        }
        if (st.n_wl == 0)
            ix_text(a, &UI_SMALL, 24, cy + 56, "Click Scan to find receivers on Wi-Fi.", IX_DIM, a->w - 48);
    } else if (st.tab == TAB_BT) {
        int on = !strcmp(st.bt_pwr, "on");
        ix_box(a, 12, cy, a->w - 24, 42, IX_CARD, IX_BORDER);
        char bhdr[128];
        snprintf(bhdr, sizeof(bhdr), "Bluetooth: %s (%s)", on ? "On" : "Off", st.bt_dev[0] ? st.bt_dev : "-");
        ix_text(a, &UI_SMALL, 24, cy + 26, bhdr, IX_TEXT, 240);
        struct ix_rect bp = { 276, cy + 8, 72, 26 }, bs = { 354, cy + 8, 64, 26 };
        ix_btn(a, bp, on ? "Turn Off" : "Turn On", 0, on); add_act(bp.x, bp.y, bp.w, bp.h, ACT_BT_PWR, 0);
        ix_btn(a, bs, "Scan", 1, 0); add_act(bs.x, bs.y, bs.w, bs.h, ACT_BT_SCAN, 0);

        cy += 50;
        ix_box(a, 12, cy, a->w - 24, 174, IX_CARD, IX_BORDER);
        for (int i = 0; i < 4; i++) {
            int idx = st.scroll + i;
            if (idx >= st.n_bt) break;
            int ry = cy + 8 + i * 40;
            int conn = strchr(st.bts[idx].flags, 'C') != NULL;
            ix_text(a, &UI_SMALL, 24, ry + 18, st.bts[idx].name, IX_TEXT, 210);
            ix_text(a, &UI_SMALL, 24, ry + 34, st.bts[idx].addr, IX_DIM, 160);
            struct ix_rect bc = { 244, ry + 6, 86, 26 }, bf = { 336, ry + 6, 78, 26 };
            ix_btn(a, bc, conn ? "Disconnect" : "Connect", !conn, conn);
            add_act(bc.x, bc.y, bc.w, bc.h, conn ? ACT_BT_DISC : ACT_BT_CONN, idx);
            ix_btn(a, bf, "Forget", 0, 0);
            add_act(bf.x, bf.y, bf.w, bf.h, ACT_BT_FORGET, idx);
        }
        if (st.n_bt == 0)
            ix_text(a, &UI_SMALL, 24, cy + 40, "Click Scan to discover nearby headphones or speakers.", IX_DIM, a->w - 48);
    } else if (st.tab == TAB_WIFI) {
        int on = strcmp(st.wifi_state, "OFF") != 0;
        ix_box(a, 12, cy, a->w - 24, 42, IX_CARD, IX_BORDER);
        char whdr[160];
        snprintf(whdr, sizeof(whdr), "%s%s%s", st.wifi_ssid[0] ? st.wifi_ssid : st.wifi_state,
                 st.wifi_ip[0] ? " - " : "", st.wifi_ip);
        ix_text(a, &UI_SMALL, 24, cy + 26, whdr, IX_TEXT, 240);
        struct ix_rect wp = { 276, cy + 8, 72, 26 }, ws = { 354, cy + 8, 64, 26 };
        ix_btn(a, wp, on ? "Turn Off" : "Turn On", 0, on); add_act(wp.x, wp.y, wp.w, wp.h, ACT_WIFI_PWR, 0);
        ix_btn(a, ws, "Scan", 1, 0); add_act(ws.x, ws.y, ws.w, ws.h, ACT_WIFI_SCAN, 0);

        cy += 48;
        ix_box(a, 12, cy, a->w - 24, 34, IX_CARD, st.wifi_pass_focus ? IX_ACCENT : IX_BORDER);
        add_act(12, cy, a->w - 24, 34, ACT_WIFI_BOX, 0);
        char plbl[96];
        snprintf(plbl, sizeof(plbl), "Password: %s", st.wifi_pass[0] ? st.wifi_pass : "(click to type for secured Wi-Fi)");
        ix_text(a, &UI_SMALL, 22, cy + 22, plbl, st.wifi_pass[0] ? IX_TEXT : IX_DIM, a->w - 44);

        cy += 40;
        ix_box(a, 12, cy, a->w - 24, 136, IX_CARD, IX_BORDER);
        for (int i = 0; i < 4; i++) {
            int idx = st.scroll + i;
            if (idx >= st.n_wifi) break;
            int ry = cy + 6 + i * 32;
            char row[128];
            snprintf(row, sizeof(row), "%s (%sdBm)", st.wifis[idx].ssid, st.wifis[idx].sig);
            ix_text(a, &UI_SMALL, 24, ry + 20, row, IX_TEXT, 270);
            struct ix_rect bj = { 324, ry + 4, 90, 24 };
            ix_btn(a, bj, "Join", 1, 0);
            add_act(bj.x, bj.y, bj.w, bj.h, ACT_WIFI_CONN, idx);
        }
        if (st.n_wifi == 0)
            ix_text(a, &UI_SMALL, 24, cy + 36, "Click Scan to list Wi-Fi networks.", IX_DIM, a->w - 48);
    } else if (st.tab == TAB_USB) {
        /* Y2 & USB tab */
        cy = 46;
        ix_box(a, 12, cy, a->w - 24, 44, IX_CARD, IX_BORDER);
        ix_text(a, &UI_SMALL, 24, cy + 18, "Brightness is set in your iPod.", IX_TEXT, a->w - 48);
        ix_text(a, &UI_SMALL, 24, cy + 36, "The host follows the guest's backlight level.", IX_DIM, a->w - 48);

        cy += 50;
        ix_box(a, 12, cy, a->w - 24, 54, IX_CARD, IX_BORDER);
        // The words here are the ones podium-usb reports as `usb_mode`, so the
        // panel, iridium-ctld and the USB daemons all name the port the same
        // way: none with storage off and no guest (the default), mtp only when
        // storage is really on the port, guest while the guest's own stack
        // owns it, and ipod/disk for Linux's exported disk.
        const char *um_lbl = !strcmp(st.usb_mode, "ipod") ? "iPod Sync"
                           : !strcmp(st.usb_mode, "disk") ? "USB Disk"
                           : !strcmp(st.usb_mode, "guest") ? "iPod (USB)"
                           : !strcmp(st.usb_mode, "none") ? "USB network only"
                           : "MTP Sync";
        char uml[64];
        snprintf(uml, sizeof(uml), "USB Gadget Mode (active: %s):", um_lbl);
        ix_text(a, &UI_SMALL, 24, cy + 18, uml, IX_TEXT, a->w - 48);
        int is_ipod = !strcmp(st.usb_mode, "ipod"), is_disk = !strcmp(st.usb_mode, "disk");
        int is_mtp = !strcmp(st.usb_mode, "mtp");
        struct ix_rect um1 = { 24, cy + 24, 126, 24 }, um2 = { 156, cy + 24, 126, 24 }, um3 = { 288, cy + 24, 126, 24 };
        ix_btn(a, um1, "MTP", 0, is_mtp); add_act(um1.x, um1.y, um1.w, um1.h, ACT_USB_MTP, 0);
        ix_btn(a, um2, "iPod Sync", 0, is_ipod); add_act(um2.x, um2.y, um2.w, um2.h, ACT_USB_IPOD, 0);
        ix_btn(a, um3, "USB Disk", 0, is_disk); add_act(um3.x, um3.y, um3.w, um3.h, ACT_USB_DISK, 0);

        cy += 60;
        ix_box(a, 12, cy, a->w - 24, 56, IX_CARD, IX_BORDER);
        char rbl[96];
        snprintf(rbl, sizeof(rbl), "USB /.rockbox fork (active: %s):", st.rb_active);
        ix_text(a, &UI_SMALL, 24, cy + 18, rbl, IX_TEXT, a->w - 48);
        for (int i = 0; i < st.n_forks && i < 4; i++) {
            struct ix_rect bf = { 24 + i * 98, cy + 25, 92, 24 };
            ix_btn(a, bf, st.forks[i], 0, strcmp(st.rb_active, st.forks[i]) == 0);
            add_act(bf.x, bf.y, bf.w, bf.h, ACT_RB_SELECT, i);
        }

        cy += 62;
        ix_box(a, 12, cy, a->w - 24, 56, IX_CARD, IX_BORDER);
        char gm[24] = "";
        FILE *mf = fopen("/data/podium/mode", "r");
        if (mf) {
            if (!fgets(gm, sizeof(gm), mf)) gm[0] = 0;
            fclose(mf);
        }
        gm[strcspn(gm, " \t\r\n")] = 0;
        int has_ipod_lib = !gm[0] || !strncmp(gm, "reprise", 7) ||
                           !strncmp(gm, "classic", 7) || !strncmp(gm, "ipod", 4) ||
                           !strncmp(gm, "iridium", 7);
        struct ix_rect bsy = { 24, cy + 10, 188, 36 };
        struct ix_rect bvnc = has_ipod_lib ? (struct ix_rect){ 224, cy + 10, 192, 36 }
                                          : (struct ix_rect){ 24, cy + 10, 392, 36 };
        char vl[48];
        snprintf(vl, sizeof(vl), "VNC: %s", !strcmp(st.vnc_mode, "remote") ? "Remote Resizable" : "On-device 360p");
        if (has_ipod_lib) {
            ix_btn(a, bsy, "Update iPod Library", 1, 0);
            add_act(bsy.x, bsy.y, bsy.w, bsy.h, ACT_LIB_SYNC, 0);
        }
        ix_btn(a, bvnc, vl, 0, !strcmp(st.vnc_mode, "remote")); add_act(bvnc.x, bvnc.y, bvnc.w, bvnc.h, ACT_VNC_MODE, 0);
    } else if (st.tab == TAB_VIDEO) {
        /* Video: the alternative Linux-side film mode, on by default until
         * RepriseOS guest film playback is smooth. */
        ix_box(a, 12, cy, a->w - 24, 112, IX_CARD, IX_BORDER);
        char vl[128];
        snprintf(vl, sizeof(vl), "Video playback: %s",
                 st.video_alt ? "Linux decoder" : "iPod video chip");
        ix_text(a, &UI_SMALL, 24, cy + 24, vl, IX_TEXT, a->w - 150);
        struct ix_rect vt = { 292, cy + 10, 124, 32 };
        ix_btn(a, vt, st.video_alt ? "Turn Off" : "Turn On", 0, st.video_alt);
        add_act(vt.x, vt.y, vt.w, vt.h, ACT_VIDEO_ALT, 0);
        ix_text(a, &UI_SMALL, 24, cy + 60, "Linux decodes the film under the iPod's own", IX_DIM, a->w - 48);
        ix_text(a, &UI_SMALL, 24, cy + 78, "controls, scrubber, subtitles and alternate audio.", IX_DIM, a->w - 48);
        ix_text(a, &UI_SMALL, 24, cy + 96, "On is recommended for RepriseOS today.", IX_DIM, a->w - 48);

        cy += 120;
        ix_box(a, 12, cy, a->w - 24, 78, IX_CARD, IX_BORDER);
        ix_text(a, &UI_SMALL, 24, cy + 22, "Off uses the iPod video chip. Experimental:", IX_TEXT, a->w - 48);
        ix_text(a, &UI_SMALL, 24, cy + 40, "baseline H.264 only, and not tried on a film yet.", IX_DIM, a->w - 48);
        ix_text(a, &UI_SMALL, 24, cy + 60, "Applies when the iPod next starts.", IX_DIM, a->w - 48);
    } else if (st.tab == TAB_DEV) {
        /* Dev / Debug: performance switches; upscale is live, GPU/RAM apply at restart. */
        ix_box(a, 12, cy, a->w - 24, 100, IX_CARD, IX_BORDER);
        char ul[96];
        snprintf(ul, sizeof(ul), "Upscaling: %s",
                 st.upscale ? "On (480x360, 1.5x)" : "Off (native 320x240)");
        ix_text(a, &UI_SMALL, 24, cy + 24, ul, IX_TEXT, a->w - 140);
        struct ix_rect ut = { 306, cy + 12, 110, 32 };
        ix_btn(a, ut, st.upscale ? "Turn Off" : "Turn On", 0, st.upscale);
        add_act(ut.x, ut.y, ut.w, ut.h, ACT_UPSCALE, 0);
        ix_text(a, &UI_SMALL, 24, cy + 64, "Native 320x240 is sharp and uses less CPU.", IX_DIM, a->w - 48);
        {
            int sx = 24, sy = cy + 82, gh = 12;
            sx = ix_text(a, &UI_SMALL, sx, sy, "Shortcut: ", IX_DIM, a->w - 48);
            ix_glyph_draw(a, UG_PREV, sx, sy, gh, IX_DIM); sx += ix_glyph_w(UG_PREV, gh) + 1;
            sx = ix_text(a, &UI_SMALL, sx, sy, " + ", IX_DIM, a->w - sx - 24);
            ix_glyph_draw(a, UG_NEXT, sx, sy, gh, IX_DIM); sx += ix_glyph_w(UG_NEXT, gh) + 1;
            sx = ix_text(a, &UI_SMALL, sx, sy, " + ", IX_DIM, a->w - sx - 24);
            ix_glyph_draw(a, UG_PLAY, sx, sy, gh, IX_DIM);
        }

        cy += 108;
        ix_box(a, 12, cy, a->w - 24, 108, IX_CARD, IX_BORDER);
        char gl[64], rl[64];
        snprintf(gl, sizeof(gl), "GPU presenter: %s", st.gpu ? "On" : "Off (CPU scaler)");
        ix_text(a, &UI_SMALL, 24, cy + 22, gl, IX_TEXT, a->w - 150);
        struct ix_rect gt = { 306, cy + 8, 110, 28 };
        ix_btn(a, gt, st.gpu ? "Turn Off" : "Turn On", 0, st.gpu);
        add_act(gt.x, gt.y, gt.w, gt.h, ACT_GPU, 0);
        ix_text(a, &UI_SMALL, 24, cy + 44, "Applies after the player restarts.", IX_DIM, a->w - 48);
        snprintf(rl, sizeof(rl), "Extra Classic RAM: %s", st.ram ? "On (96 MB)" : "Off (64 MB)");
        ix_text(a, &UI_SMALL, 24, cy + 72, rl, IX_TEXT, a->w - 150);
        struct ix_rect rt = { 306, cy + 58, 110, 28 };
        ix_btn(a, rt, st.ram ? "Turn Off" : "Turn On", 0, st.ram);
        add_act(rt.x, rt.y, rt.w, rt.h, ACT_RAM, 0);
        ix_text(a, &UI_SMALL, 24, cy + 94, "Applies when the guest next starts.", IX_DIM, a->w - 48);
    }

    /* Footer status line */
    ix_fill(a, 0, a->h - 24, a->w, 24, IX_BTN);
    ix_text(a, &UI_SMALL, 12, a->h - 7, st.status_msg[0] ? st.status_msg : "Ready", IX_DIM, a->w - 24);
    ix_present(a);
}

static void handle_click(struct ix_app *a, int x, int y)
{
    char out[4096];
    for (int i = 0; i < st.n_acts; i++) {
        if (!ix_hit(st.acts[i].r, x, y)) continue;
        int k = st.acts[i].kind, idx = st.acts[i].idx;
        if (k == ACT_TAB) {
            st.tab = (enum tab_id)idx;
            st.scroll = 0;
            st.wifi_pass_focus = 0;
            if (st.tab == TAB_AUDIO) refresh_wireless_list(0);
            if (st.tab == TAB_BT) refresh_bt_list();
            if (st.tab == TAB_USB) refresh_usb_forks();
            refresh_status();
        } else if (k == ACT_VOL_DN) {
            run_ctl(out, sizeof(out), "volume", "-5", NULL, NULL, NULL); refresh_status();
        } else if (k == ACT_VOL_UP) {
            run_ctl(out, sizeof(out), "volume", "+5", NULL, NULL, NULL); refresh_status();
        } else if (k == ACT_VOL_MUTE) {
            run_ctl(out, sizeof(out), "volume", "toggle", NULL, NULL, NULL); refresh_status();
        } else if (k == ACT_ROUTE_AUTO) {
            run_ctl(out, sizeof(out), "audio", "set", "auto", NULL, NULL); refresh_status();
        } else if (k == ACT_ROUTE_SPK) {
            run_ctl(out, sizeof(out), "audio", "set", "speaker", NULL, NULL); refresh_status();
        } else if (k == ACT_ROUTE_HP) {
            run_ctl(out, sizeof(out), "audio", "set", "headphones", NULL, NULL); refresh_status();
        } else if (k == ACT_WL_SCAN) {
            snprintf(st.status_msg, sizeof(st.status_msg), "Scanning AirPlay / Cast / DLNA...");
            render_ui(a);
            refresh_wireless_list(1);
            snprintf(st.status_msg, sizeof(st.status_msg), "Found %d wireless receiver(s)", st.n_wl);
        } else if (k == ACT_WL_STOP) {
            run_ctl(out, sizeof(out), "audio", "wireless-stop", NULL, NULL, NULL);
            snprintf(st.status_msg, sizeof(st.status_msg), "Wireless audio stopped");
        } else if (k == ACT_WL_START) {
            snprintf(st.status_msg, sizeof(st.status_msg), "Starting %s...", st.wls[idx].name);
            render_ui(a);
            int rc = run_ctl(out, sizeof(out), "audio", "wireless-start", st.wls[idx].id, NULL, NULL);
            snprintf(st.status_msg, sizeof(st.status_msg), rc == 0 ? "Casting audio" : "Failed to start stream");
        } else if (k == ACT_BT_PWR) {
            const char *tgt = !strcmp(st.bt_pwr, "on") ? "off" : "on";
            run_ctl(out, sizeof(out), "bt", "power", tgt, NULL, NULL);
            refresh_status();
            refresh_bt_list();
        } else if (k == ACT_BT_SCAN) {
            snprintf(st.status_msg, sizeof(st.status_msg), "Scanning Bluetooth (~8s)...");
            render_ui(a);
            run_ctl(out, sizeof(out), "bt", "scan", NULL, NULL, NULL);
            refresh_bt_list();
            snprintf(st.status_msg, sizeof(st.status_msg), "Found %d Bluetooth device(s)", st.n_bt);
        } else if (k == ACT_BT_CONN || k == ACT_BT_DISC || k == ACT_BT_FORGET) {
            const char *op = k == ACT_BT_CONN ? "connect" : k == ACT_BT_DISC ? "disconnect" : "forget";
            snprintf(st.status_msg, sizeof(st.status_msg), "Bluetooth %s %s...", op, st.bts[idx].name);
            render_ui(a);
            int rc = run_ctl(out, sizeof(out), "bt", op, st.bts[idx].addr, NULL, NULL);
            refresh_status();
            refresh_bt_list();
            snprintf(st.status_msg, sizeof(st.status_msg), rc == 0 ? "Bluetooth updated" : "Bluetooth action failed");
        } else if (k == ACT_WIFI_PWR) {
            const char *tgt = strcmp(st.wifi_state, "OFF") != 0 ? "off" : "on";
            run_ctl(out, sizeof(out), "wifi", "power", tgt, NULL, NULL);
            refresh_status();
        } else if (k == ACT_WIFI_SCAN) {
            snprintf(st.status_msg, sizeof(st.status_msg), "Scanning Wi-Fi networks...");
            render_ui(a);
            st.n_wifi = 0;
            if (run_ctl(out, sizeof(out), "wifi", "scan", NULL, NULL, NULL) == 0) {
                for (char *p = out; p && *p && st.n_wifi < MAX_LIST; ) {
                    char *nl = strchr(p, '\n');
                    if (nl) *nl++ = 0;
                    char *f[4] = { 0 };
                    if (split_tabs(p, f, 4) >= 4 && f[3][0]) {
                        struct wifi_entry *w = &st.wifis[st.n_wifi++];
                        snprintf(w->sig, sizeof(w->sig), "%s", f[1]);
                        snprintf(w->sec, sizeof(w->sec), "%s", f[2]);
                        snprintf(w->ssid, sizeof(w->ssid), "%s", f[3]);
                    }
                    p = nl;
                }
            }
            snprintf(st.status_msg, sizeof(st.status_msg), "Found %d Wi-Fi network(s)", st.n_wifi);
        } else if (k == ACT_WIFI_BOX) {
            st.wifi_pass_focus = 1;
        } else if (k == ACT_WIFI_CONN) {
            snprintf(st.status_msg, sizeof(st.status_msg), "Joining %s...", st.wifis[idx].ssid);
            render_ui(a);
            int rc = run_ctl(out, sizeof(out), "wifi", "join", st.wifis[idx].ssid, st.wifi_pass, NULL);
            refresh_status();
            snprintf(st.status_msg, sizeof(st.status_msg), rc == 0 ? "Connected to Wi-Fi" : "Could not join network");
        } else if (k == ACT_GPU || k == ACT_RAM) {
            const char *cmd = k == ACT_GPU ? "gpu" : "ram";
            int on = k == ACT_GPU ? st.gpu : st.ram;
            int rc = run_ctl(out, sizeof(out), cmd, on ? "off" : "on", NULL, NULL, NULL);
            refresh_status();
            snprintf(st.status_msg, sizeof(st.status_msg), "%s %s - applies after restart",
                     k == ACT_GPU ? "GPU presenter" : "Extra RAM",
                     on ? "off" : "on");
            if (rc != 0)
                snprintf(st.status_msg, sizeof(st.status_msg), "Could not save the setting");
        } else if (k == ACT_USB_MTP || k == ACT_USB_IPOD || k == ACT_USB_DISK) {
            const char *m = k == ACT_USB_IPOD ? "ipod" : k == ACT_USB_DISK ? "disk" : "mtp";
            snprintf(st.status_msg, sizeof(st.status_msg), "Switching USB mode to %s...", m);
            render_ui(a);
            int rc = run_ctl(out, sizeof(out), "usb", "mode", m, NULL, NULL);
            refresh_status();
            snprintf(st.status_msg, sizeof(st.status_msg), rc == 0 ? "USB gadget mode updated" : "USB mode switch failed");
        } else if (k == ACT_RB_SELECT) {
            int rc = run_ctl(out, sizeof(out), "usb", "select", st.forks[idx], NULL, NULL);
            refresh_status();
            snprintf(st.status_msg, sizeof(st.status_msg), rc == 0 ? "Active /.rockbox fork updated" : "USB fork switch failed");
        } else if (k == ACT_LIB_SYNC) {
            snprintf(st.status_msg, sizeof(st.status_msg), "Syncing iTunesDB & ArtworkDB...");
            render_ui(a);
            int rc = run_ctl(out, sizeof(out), "library-sync", NULL, NULL, NULL, NULL);
            snprintf(st.status_msg, sizeof(st.status_msg), rc == 0 ? "Library synced cleanly" : "Sync failed");
        } else if (k == ACT_VNC_MODE) {
            const char *nxt = !strcmp(st.vnc_mode, "remote") ? "mirror" : "remote";
            run_ctl(out, sizeof(out), "vnc-mode", nxt, NULL, NULL, NULL);
            refresh_status();
            snprintf(st.status_msg, sizeof(st.status_msg), "VNC mode saved (takes effect next desktop start)");
        } else if (k == ACT_UPSCALE) {
            const char *nxt = st.upscale ? "off" : "on";
            int rc = run_ctl(out, sizeof(out), "upscale", nxt, NULL, NULL, NULL);
            refresh_status();
            snprintf(st.status_msg, sizeof(st.status_msg), rc == 0 ? "Upscaling updated" : "Upscaling update failed");
        } else if (k == ACT_VIDEO_ALT) {
            const char *nxt = st.video_alt ? "off" : "on";
            int rc = run_ctl(out, sizeof(out), "video-alt", nxt, NULL, NULL, NULL);
            refresh_status();
            snprintf(st.status_msg, sizeof(st.status_msg),
                     rc == 0 ? "Video playback saved - applies when the iPod next starts"
                             : "Could not save the video setting");
        }
        render_ui(a);
        return;
    }
}

int main(int argc, char **argv)
{
    const char *render_ppm = NULL;
    memset(&st, 0, sizeof(st));
    st.vol = 65; st.bri = 200; st.bri_max = 255;
    snprintf(st.rb_active, sizeof(st.rb_active), "default");
    // Until the first status arrives the port has no storage on it (the
    // default with no guest running), so the panel starts from that word
    // rather than from MTP, which it never is unless the owner opted in.
    snprintf(st.usb_mode, sizeof(st.usb_mode), "none");
    snprintf(st.vnc_mode, sizeof(st.vnc_mode), "mirror");
    st.upscale = 1;
    st.video_alt = 1;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "audio")) st.tab = TAB_AUDIO;
        else if (!strcmp(argv[i], "bluetooth")) st.tab = TAB_BT;
        else if (!strcmp(argv[i], "wifi")) st.tab = TAB_WIFI;
        else if (!strcmp(argv[i], "usb")) st.tab = TAB_USB;
        else if (!strcmp(argv[i], "video")) st.tab = TAB_VIDEO;
        else if (!strcmp(argv[i], "dev") || !strcmp(argv[i], "debug")) st.tab = TAB_DEV;
        else if (!strcmp(argv[i], "--render-ppm") && i + 1 < argc) render_ppm = argv[++i];
    }

    refresh_status();
    if (st.tab == TAB_AUDIO) refresh_wireless_list(0);
    if (st.tab == TAB_BT) refresh_bt_list();
    if (st.tab == TAB_USB) refresh_usb_forks();

    struct ix_app app;
    if (render_ppm) {
        if (ix_open_headless(&app, WIN_W, WIN_H) != 0) return 1;
        render_ui(&app);
        int rc = ix_save_ppm(&app, render_ppm);
        ix_close(&app);
        return rc == 0 ? 0 : 1;
    }

    if (ix_open(&app, "Y2 Control Center", "iridium-y2-settings", WIN_W, WIN_H) != 0) {
        fprintf(stderr, "iridium-y2-settings: cannot connect to X display\n");
        return 1;
    }
    render_ui(&app);

    for (;;) {
        struct ix_event ev;
        int r = ix_poll_event(&app, 4000, &ev);
        if (r < 0) break;
        if (r == 0) {
            refresh_status();
            render_ui(&app);
            continue;
        }
        if (ev.type == IX_EV_CLOSE) break;
        if (ev.type == IX_EV_EXPOSE) render_ui(&app);
        else if (ev.type == IX_EV_WHEEL_UP && st.scroll > 0) { st.scroll--; render_ui(&app); }
        else if (ev.type == IX_EV_WHEEL_DOWN) { st.scroll++; render_ui(&app); }
        else if (ev.type == IX_EV_CLICK) handle_click(&app, ev.x, ev.y);
        else if (ev.type == IX_EV_KEY && st.tab == TAB_WIFI && st.wifi_pass_focus) {
            size_t pl = strlen(st.wifi_pass);
            if (ev.key == IXK_BACKSPACE && pl > 0) st.wifi_pass[--pl] = 0;
            else if (ev.key == IXK_CHAR && pl + 1 < sizeof(st.wifi_pass)) {
                st.wifi_pass[pl++] = ev.ch; st.wifi_pass[pl] = 0;
            }
            render_ui(&app);
        }
    }
    ix_close(&app);
    return 0;
}
