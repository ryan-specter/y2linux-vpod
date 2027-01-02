/*
 * vpod-y2reborn-panel: the Y2 Reborn front end.
 *
 * The Y2Reborn / Y2Linux app package does not borrow a desktop window or the
 * Iridium shell: its own surface is this 480x360 panel UI, driven by the
 * physical wheel and five buttons through the shared key bytes. It renders
 * the vPod Reborn chrome (launch splash, storage onboarding, Play shelf,
 * Get More, Gaming Extras, catalog updates, System) and presents the guest's
 * own 320x240 RGB565 frames unmodified inside it when the runner sends them.
 *
 * The guest owns the screen: no pixel of a frame is redrawn here, only
 * letterboxed 1:1 in the panel.
 *
 * Build: cc -O2 -Wall -Wextra -o vpod-y2reborn-panel vpod-y2reborn-panel.c
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "y2reborn-font.h"

#define PANEL_W 480
#define PANEL_H 360
#define GUEST_W 320
#define GUEST_H 240

static uint16_t fb[PANEL_W * PANEL_H];

/* Reborn palette: night-teal ground, mint accent, warm highlight. */
#define C_BG0    0x08A3 /* #0B1418 */
#define C_BG1    0x1125 /* #12242B */
#define C_SURFACE 0x1105 /* #12222A */
#define C_CARD   0x1187 /* #14303A */
#define C_CARD_HI 0x1A2A /* #1B4452 */
#define C_LINE   0x2A8B /* #2A515E */
#define C_ACCENT 0x5F5A /* #5EEAD4 */ /* mint, ~#5EEAD4 */
#define C_WARM   0xFDCD /* #FFB86B */ /* amber, ~#FFB86B */
#define C_INK    0xEFBE /* #EAF6F4 */ /* near white */
#define C_MUTED  0x7D15 /* #7FA3A8 */
#define C_DIM    0x4B0D /* #4A6068 */
#define C_RED    0xFB4F /* #FF6B7A */
#define C_DARK   0x0083 /* #06121A */

static uint16_t mix565(uint16_t a, uint16_t b, int t /*0..256*/) {
    int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
    int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    int r = ar + ((br - ar) * t) / 256;
    int g = ag + ((bg - ag) * t) / 256;
    int bl = ab + ((bb - ab) * t) / 256;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

static void fill(uint16_t c) {
    for (int i = 0; i < PANEL_W * PANEL_H; i++) fb[i] = c;
}

static void backdrop(void) {
    for (int y = 0; y < PANEL_H; y++) {
        uint16_t c = mix565(C_BG0, C_BG1, (y * 256) / PANEL_H);
        for (int x = 0; x < PANEL_W; x++) fb[y * PANEL_W + x] = c;
    }
}

static void px(int x, int y, uint16_t c) {
    if (x >= 0 && y >= 0 && x < PANEL_W && y < PANEL_H) fb[y * PANEL_W + x] = c;
}

static void rect(int x, int y, int w, int h, uint16_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > PANEL_W) w = PANEL_W - x;
    if (y + h > PANEL_H) h = PANEL_H - y;
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) fb[j * PANEL_W + i] = c;
}

static int rr_inside(int x, int y, int w, int h, int r) {
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    int cx, cy;
    if (x < r) cx = r; else if (x > w - r - 1) cx = w - r - 1; else return 1;
    if (y < r) cy = r; else if (y > h - r - 1) cy = h - r - 1; else return 1;
    int dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

static void rrect(int x, int y, int w, int h, int r, uint16_t c) {
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= PANEL_H) continue;
        for (int i = 0; i < w; i++) {
            int px_ = x + i;
            if (px_ < 0 || px_ >= PANEL_W) continue;
            if (rr_inside(i, j, w, h, r)) fb[py * PANEL_W + px_] = c;
        }
    }
}

static void rrect_stroke(int x, int y, int w, int h, int r, int t, uint16_t c) {
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= PANEL_H) continue;
        for (int i = 0; i < w; i++) {
            int px_ = x + i;
            if (px_ < 0 || px_ >= PANEL_W) continue;
            if (rr_inside(i, j, w, h, r) &&
                !(i >= t && j >= t && i < w - t && j < h - t &&
                  rr_inside(i - t, j - t, w - 2 * t, h - 2 * t, r > t ? r - t : 0)))
                fb[py * PANEL_W + px_] = c;
        }
    }
}

static int text_w(const char *s, int scale) {
    int w = 0;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch < Y2F_FIRST || ch > Y2F_LAST) ch = '?';
        w += y2f_glyphs[ch - Y2F_FIRST].adv;
    }
    return w * scale;
}

static void text(int x, int y, const char *s, int scale, uint16_t c) {
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch < Y2F_FIRST || ch > Y2F_LAST) ch = '?';
        const struct y2f_glyph *g = &y2f_glyphs[ch - Y2F_FIRST];
        for (int r = 0; r < Y2F_HEIGHT; r++) {
            uint16_t bits = g->rows[r];
            for (int col = 0; col < 12; col++) {
                if (!((bits >> (15 - col)) & 1)) continue;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        px(x + col * scale + sx, y + r * scale + sy, c);
            }
        }
        x += g->adv * scale;
    }
}

static void text_fit(int x, int y, int maxw, const char *s, int scale, uint16_t c) {
    char buf[160];
    size_t n = strlen(s);
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, s, n);
    buf[n] = 0;
    if (text_w(buf, scale) <= maxw) { text(x, y, buf, scale, c); return; }
    int dots = text_w("...", scale);
    while (n > 0 && text_w(buf, scale) + dots > maxw) buf[--n] = 0;
    strcat(buf, "...");
    text(x, y, buf, scale, c);
}

/* ---------- small file helpers ---------- */

static void mkdirs(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0) { fclose(f); return NULL; }
    rewind(f);
    char *buf = malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    buf[got] = 0;
    fclose(f);
    return buf;
}

static int write_file(const char *path, const char *data) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fwrite(data, 1, strlen(data), f);
    fclose(f);
    return 0;
}

static int write_file_bytes(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int ok = (fwrite(data, 1, len, f) == len) ? 0 : -1;
    if (fclose(f) != 0) ok = -1;
    return ok;
}

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

/* ---------- model ---------- */

struct game {
    char id[64], name[80], version[32], publisher[80], released[24], desc[160], folder[256];
};

struct cat_item {
    char kind[16], id[64], name[80], version[24], state[16];
    long bytes;
};

struct upd_item {
    char kind[16], id[64], name[80], version[24];
};

enum screen {
    SC_SPLASH, SC_ONBOARD, SC_PLAY, SC_GETMORE, SC_EXTRAS, SC_UPDATES,
    SC_SYSTEM, SC_PROGRESS, SC_GUEST
};

struct app {
    enum screen screen;
    const char *state_dir, *drive, *tmp, *ctl, *root;
    char choice_file[512];
    int sel, scroll;
    int onboard_sel;
    char status[200];
    struct game games[64];
    int ngames;
    struct cat_item cat[256];
    int ncat;
    struct upd_item upd[64];
    int nupd;
    char cat_state[64];
    int gx_on, gx_paused, gx_slots_n, gx_rewind_frames;
    long gx_rewind_span_ms;
    char gx_last[48], gx_slots[128];
    unsigned gx_seq;
    int prog_pct, prog_error;
    long long prog_bytes_done, prog_bytes_total;
    int prog_eta_sec;
    char prog_file[600];
    char prog_title[128], prog_note[128];
    char mode[16];
    int cap_fm, cap_usb;
    char drive_scope[32];
    int guest_visible;      /* a game is running: show guest frames */
    int play_mode;          /* Play build: paint the guest only while a game runs */
    int guest_has_frame;
    uint16_t guest[GUEST_W * GUEST_H];
    int guest_life;         /* GAME_LIFE state from IPE1 kind 7, if sent */
    int clicker_on;         /* CLICKER state from IPE1 kind 8 (default 1) */
    int expose_firmware;    /* Play option: keep showing guest firmware UI */
    long seq;
};

static struct app A;

static void app_paths(void) {
    if (!A.state_dir) A.state_dir = getenv("VPOD_STATE_DIR") ? getenv("VPOD_STATE_DIR") : ".";
    if (!A.drive) A.drive = getenv("VDISK") ? getenv("VDISK") : "";
    if (!A.tmp) A.tmp = getenv("RUNNER_TMP") ? getenv("RUNNER_TMP") : A.state_dir;
    if (!A.ctl) A.ctl = getenv("VPOD_INSTALL_CTL") ? getenv("VPOD_INSTALL_CTL") : "vpod-y2reborn-install-ctl";
    if (!A.root) A.root = getenv("VPOD_PACKAGE_DIR") ? getenv("VPOD_PACKAGE_DIR") : ".";
    snprintf(A.choice_file, sizeof A.choice_file, "%s/storage.choice",
             getenv("VPOD_STORAGE_CHOICE") ? getenv("VPOD_STORAGE_CHOICE") : A.state_dir);
    snprintf(A.mode, sizeof A.mode, "%s", getenv("VPOD_EMU_MODE") ? getenv("VPOD_EMU_MODE") : "performance");
    snprintf(A.drive_scope, sizeof A.drive_scope, "%s", getenv("VPOD_DRIVE_SCOPE") ? getenv("VPOD_DRIVE_SCOPE") : "sd-root");
    const char *fm = getenv("PODIUM_FM_SYSFS");
    A.cap_fm = fm && strcmp(fm, "/nonexistent") != 0 ? 1 : 0;
    const char *uh = getenv("VPOD_CAP_USB_PASSTHROUGH");
    A.cap_usb = uh && strcmp(uh, "1") == 0 ? 1 : 0;
}

/* Read an XML Manifest.plist string value for a key (good enough for the
 * RepriseOS homebrew manifest shape). */
static void plist_str(const char *xml, const char *key, char *out, size_t n) {
    out[0] = 0;
    char pat[96];
    snprintf(pat, sizeof pat, "<key>%s</key>", key);
    const char *p = strstr(xml, pat);
    if (!p) return;
    p += strlen(pat);
    while (*p && isspace((unsigned char)*p)) p++;
    if (strncmp(p, "<string>", 8) != 0) return;
    p += 8;
    const char *e = strstr(p, "</string>");
    if (!e) return;
    size_t len = (size_t)(e - p);
    if (len >= n) len = n - 1;
    memcpy(out, p, len);
    out[len] = 0;
    char *t = strchr(out, '\n');
    if (t) *t = 0;
}

static int name_cmp(const void *a, const void *b) {
    const struct game *x = a, *y = b;
    return strcasecmp(x->name, y->name);
}

static void load_games(void) {
    A.ngames = 0;
    if (!A.drive || !*A.drive) return;
    char dirp[512];
    snprintf(dirp, sizeof dirp, "%s/Reprise/Games", A.drive);
    DIR *d = opendir(dirp);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) && A.ngames < 64) {
        if (de->d_name[0] == '.' || de->d_name[0] == '_') continue;
        char mpath[768];
        snprintf(mpath, sizeof mpath, "%s/%s/Manifest.plist", dirp, de->d_name);
        char *xml = read_all(mpath);
        if (!xml) continue;
        struct game *g = &A.games[A.ngames];
        memset(g, 0, sizeof *g);
        snprintf(g->id, sizeof g->id, "%s", de->d_name);
        snprintf(g->folder, sizeof g->folder, "%s/%s", dirp, de->d_name);
        plist_str(xml, "Name", g->name, sizeof g->name);
        if (!g->name[0]) snprintf(g->name, sizeof g->name, "%s", de->d_name);
        plist_str(xml, "Version", g->version, sizeof g->version);
        plist_str(xml, "Publisher", g->publisher, sizeof g->publisher);
        if (!g->publisher[0]) plist_str(xml, "Developer", g->publisher, sizeof g->publisher);
        if (!g->publisher[0]) plist_str(xml, "Author", g->publisher, sizeof g->publisher);
        plist_str(xml, "Released", g->released, sizeof g->released);
        if (!g->released[0]) plist_str(xml, "ReleaseDate", g->released, sizeof g->released);
        plist_str(xml, "Description", g->desc, sizeof g->desc);
        free(xml);
        A.ngames++;
    }
    closedir(d);
    qsort(A.games, (size_t)A.ngames, sizeof A.games[0], name_cmp);
}

static void load_gx(void) {
    char p[600];
    snprintf(p, sizeof p, "%s/gaming-extras", A.state_dir);
    char *v = read_all(p);
    int def = getenv("VPOD_PLAY") && strcmp(getenv("VPOD_PLAY"), "1") == 0 ? 1 : 0;
    A.gx_on = v ? (atoi(trim(v)) != 0) : def;
    free(v);
    A.gx_paused = 0;
    A.gx_last[0] = 0;
    A.gx_slots[0] = 0;
    A.gx_slots_n = 0;
    A.gx_rewind_frames = 0;
    A.gx_rewind_span_ms = 0;
    char sp[600];
    snprintf(sp, sizeof sp, "%s/gx.state", A.tmp);
    char *st = read_all(sp);
    if (!st) return;
    for (char *line = strtok(st, "\n"); line; line = strtok(NULL, "\n")) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(line), *val = trim(eq + 1);
        if (!strcmp(k, "paused")) A.gx_paused = atoi(val);
        else if (!strcmp(k, "last")) snprintf(A.gx_last, sizeof A.gx_last, "%s", val);
        else if (!strcmp(k, "slots")) snprintf(A.gx_slots, sizeof A.gx_slots, "%s", val);
        else if (!strcmp(k, "rewind_frames")) A.gx_rewind_frames = atoi(val);
        else if (!strcmp(k, "rewind_span_ms")) A.gx_rewind_span_ms = atol(val);
    }
    free(st);
    if (A.gx_slots[0]) {
        for (char *s = strtok(A.gx_slots, ","); s; s = strtok(NULL, ",")) A.gx_slots_n++;
    }
}

static void gx_send(const char *verb, const char *arg) {
    char tmp[700], dst[700], line[160];
    snprintf(tmp, sizeof tmp, "%s/gx.cmd.tmp", A.tmp);
    snprintf(dst, sizeof dst, "%s/gx.cmd", A.tmp);
    A.gx_seq++;
    if (arg && *arg) snprintf(line, sizeof line, "%u %s %s\n", A.gx_seq, verb, arg);
    else snprintf(line, sizeof line, "%u %s\n", A.gx_seq, verb);
    if (write_file(tmp, line) == 0) rename(tmp, dst);
}

static void set_gx_on(int on) {
    A.gx_on = on ? 1 : 0;
    char p[600];
    snprintf(p, sizeof p, "%s/gaming-extras", A.state_dir);
    write_file(p, A.gx_on ? "1\n" : "0\n");
}

static void parse_progress_file(void) {
    if (!A.prog_file[0]) return;
    char *raw = read_all(A.prog_file);
    if (!raw) return;
    int pct = -1, eta = -1;
    long long done = -1, total = -1;
    char phase[64] = "";
    int n = sscanf(raw, "%d\t%63[^\t\r\n]\t%lld\t%lld\t%d",
                   &pct, phase, &done, &total, &eta);
    free(raw);
    if (n < 1 || pct < 0 || pct > 100) return;
    A.prog_pct = pct;
    if (phase[0]) snprintf(A.prog_note, sizeof A.prog_note, "%s", phase);
    if (n >= 3) A.prog_bytes_done = done;
    if (n >= 4) A.prog_bytes_total = total;
    if (n >= 5) A.prog_eta_sec = eta;
}

/* Run the install-ctl with a simple "start\n" stop token stream. */
static int run_ctl(const char *arg1, const char *arg2, const char *arg3) {
    char cmd[1024];
    A.prog_bytes_done = -1;
    A.prog_bytes_total = -1;
    A.prog_eta_sec = -1;
    snprintf(A.prog_file, sizeof A.prog_file, "%s/install-progress", A.state_dir);
    unlink(A.prog_file);
    setenv("VPOD_PROGRESS_FILE", A.prog_file, 1);
    snprintf(cmd, sizeof cmd, "%s %s %s %s 2>&1", A.ctl, arg1, arg2 ? arg2 : "", arg3 ? arg3 : "");
    FILE *p = popen(cmd, "r");
    if (!p) return 1;
    char line[1024];
    while (fgets(line, sizeof line, p)) {
        char *t = trim(line);
        if (strncmp(t, "PROGRESS\t", 9) == 0) {
            /* PROGRESS kind id done total note */
            char kind[24] = "", id[64] = "", note[128] = "";
            long done = 0, total = 0;
            sscanf(t + 9, "%23[^\t]\t%63[^\t]\t%ld\t%ld\t%127[^\n]", kind, id, &done, &total, note);
            if (total > 0) A.prog_pct = (int)((done * 100) / total);
            else if (done == 0) A.prog_pct = 5;
            snprintf(A.prog_note, sizeof A.prog_note, "%s", note);
            if (strstr(note, "failed")) A.prog_error = 1;
        } else if (strncmp(t, "error\t", 6) == 0) {
            snprintf(A.status, sizeof A.status, "%s", t + 6);
            A.prog_error = 1;
        } else if (strncmp(t, "ok\tcatalog", 10) == 0) {
            long n = 0, u = 0;
            sscanf(t, "ok\tcatalog\t%ld\t%ld", &n, &u);
            snprintf(A.cat_state, sizeof A.cat_state, "%ld items  -  %ld updates", n, u);
        } else if (strncmp(t, "ok\t", 3) == 0) {
            snprintf(A.cat_state, sizeof A.cat_state, "%s", t);
        }
    }
    int rc = pclose(p);
    parse_progress_file();
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : 1;
}

static void load_catalog(void) {
    A.ncat = 0;
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "%s --list all 2>/dev/null", A.ctl);
    FILE *p = popen(cmd, "r");
    if (!p) return;
    char line[512];
    while (fgets(line, sizeof line, p) && A.ncat < 256) {
        char *t = trim(line);
        struct cat_item *it = &A.cat[A.ncat];
        char bytes[24] = "";
        if (sscanf(t, "%15[^\t]\t%63[^\t]\t%79[^\t]\t%23[^\t]\t%23[^\t]\t%15[^\t]",
                   it->kind, it->id, it->name, it->version, bytes, it->state) != 6)
            continue;
        it->bytes = atol(bytes);
        it->name[79] = it->id[63] = it->kind[15] = it->state[15] = 0;
        A.ncat++;
    }
    pclose(p);
}

static void load_updates(void) {
    A.nupd = 0;
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "%s --updates 2>/dev/null", A.ctl);
    FILE *p = popen(cmd, "r");
    if (!p) return;
    char line[512];
    while (fgets(line, sizeof line, p) && A.nupd < 64) {
        char *t = trim(line);
        struct upd_item *u = &A.upd[A.nupd];
        if (sscanf(t, "%15[^\t]\t%63[^\t]\t%79[^\t]\t%23[^\n]", u->kind, u->id, u->name, u->version) != 4)
            continue;
        A.nupd++;
    }
    pclose(p);
}

/* ---------- actions ---------- */

static void save_storage_choice(const char *scope, const char *loc) {
    mkdirs(A.state_dir);
    char data[600];
    snprintf(data, sizeof data, "VPOD_DRIVE_SCOPE=%s\nVPOD_DRIVE_LOCATION=%s\n", scope, loc ? loc : "");
    write_file(A.choice_file, data);
    snprintf(A.drive_scope, sizeof A.drive_scope, "%s", scope);
    mkdirs(A.state_dir);
}

static void write_play_request(const char *game_id) {
    if (!A.drive || !*A.drive) return;
    char dir[600], req[700], f[400];
    snprintf(dir, sizeof dir, "%s/Reprise/Data/Extensions/play-launcher", A.drive);
    mkdirs(dir);
    snprintf(f, sizeof f, "%s/status", dir);
    unlink(f);
    snprintf(req, sizeof req, "%s/request", dir);
    char id[96];
    snprintf(id, sizeof id, "%s\n", game_id);
    write_file(req, id);
    /* Play keeps RepriseOS USB debug on: seed the usb-debug settings store. */
    char ud[600];
    snprintf(ud, sizeof ud, "%s/Reprise/Data/Extensions/usb-debug/.settings", A.drive);
    mkdirs(ud);
    snprintf(f, sizeof f, "%s/0003", ud);
    write_file_bytes(f, "\x01\x04\x01\x00\x00\x00", 6);
    snprintf(f, sizeof f, "%s/0002", ud);
    write_file_bytes(f, "\x01\x04\x00\x00\x00\x00", 6);
}

/* ---------- rendering ---------- */

static void chrome_top(const char *title) {
    /* Reborn top bar: wordmark + section title + wheel row index. */
    text(20, 12, "vPod", 2, C_INK);
    int w = text_w("vPod", 2);
    rrect(20 + w + 8, 14, 62, 18, 9, C_CARD);
    text(20 + w + 16, 18, "REBORN", 1, C_ACCENT);
    if (title) {
        int tw = text_w(title, 2);
        text(PANEL_W - 20 - tw, 12, title, 2, C_INK);
    }
    rect(0, 44, PANEL_W, 1, C_LINE);
}

static void chrome_footer(const char *legend) {
    rect(0, PANEL_H - 30, PANEL_W, 1, C_LINE);
    text(20, PANEL_H - 20, legend, 1, C_MUTED);
}

static void draw_splash(void) {
    fill(C_BG0);
    /* soft mint glow band behind the wordmark */
    for (int y = 96; y < 196; y++) {
        int d = y - 146;
        if (d < 0) d = -d;
        int a = 120 - d * 3;
        if (a <= 0) continue;
        for (int x = 60; x < PANEL_W - 60; x++)
            fb[y * PANEL_W + x] = mix565(C_BG0, 0x1B6B, a);
    }
    const char *word = "vPod";
    int w = text_w(word, 4);
    text((PANEL_W - w) / 2, 112, word, 4, C_INK);
    rect((PANEL_W - w) / 2, 112 + 4 * Y2F_HEIGHT + 6, w, 3, C_ACCENT);
    const char *tag = "REBORN";
    int tw = text_w(tag, 2);
    text((PANEL_W - tw) / 2 - 16, 158, tag, 2, C_ACCENT);
    rrect((PANEL_W + tw) / 2 - 4, 160, 10, 10, 5, C_WARM);
    const char *sub = "iPod Classic, reborn for Y2";
    text((PANEL_W - text_w(sub, 1)) / 2, 206, sub, 1, C_MUTED);
    /* slim launch progress shimmer */
    rrect(150, 244, 180, 6, 3, C_CARD);
    rrect(150, 244, 96, 6, 3, C_ACCENT);
    const char *foot = "org.vpod.classic   -   Y2Reborn SDK";
    text((PANEL_W - text_w(foot, 1)) / 2, 322, foot, 1, C_DIM);
}

static const char *ONBOARD_TITLES[3] = {
    "Whole microSD card",
    "A folder on the card",
    "vPod's own folder",
};
static const char *ONBOARD_SUBS[3] = {
    "Recommended. The card itself is the iPod drive; every file stays where it is.",
    "A folder on the card is the drive, e.g. /media/sd/vpod.",
    "Keep the drive inside vPod's app storage; nothing on the card is touched.",
};

static void draw_onboard(void) {
    backdrop();
    chrome_top("Storage");
    text(24, 58, "Where should vPod keep its files?", 2, C_INK);
    for (int i = 0; i < 3; i++) {
        int y = 96 + i * 74;
        int selected = A.onboard_sel == i;
        rrect(24, y, PANEL_W - 48, 62, 12, selected ? C_CARD_HI : C_CARD);
        if (selected) rrect_stroke(24, y, PANEL_W - 48, 62, 12, 2, C_ACCENT);
        text(44, y + 12, ONBOARD_TITLES[i], 2, selected ? C_INK : C_INK);
        text_fit(44, y + 38, PANEL_W - 110, ONBOARD_SUBS[i], 1, C_MUTED);
        if (i == 0) {
            rrect(PANEL_W - 24 - 108, y + 10, 86, 18, 9, C_WARM);
            text(PANEL_W - 24 - 100, y + 14, "SUGGESTED", 1, C_DARK);
        }
        if (selected) rrect(34, y + 26, 4, 10, 2, C_ACCENT);
    }
    chrome_footer("Wheel move    -    Select choose    -    choice is saved for later launches");
}

static uint16_t tile_color(const char *id) {
    unsigned h = 2166136261u;
    for (const char *p = id; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    static const uint16_t pal[6] = {0x2D34, 0x4C7F, 0x7B5E, 0xCB5E, 0xF48B, 0x5E4F};
    return pal[h % 6];
}

static void draw_game_tile(int x, int y, const struct game *g, int selected) {
    rrect(x, y, 56, 56, 10, selected ? C_ACCENT : tile_color(g->id));
    char initial[2] = { (char)toupper((unsigned char)g->name[0]), 0 };
    int w = text_w(initial, 3);
    text(x + (56 - w) / 2, y + (56 - 3 * Y2F_HEIGHT) / 2, initial, 3,
         selected ? C_DARK : C_INK);
}

static void draw_play(void) {
    backdrop();
    chrome_top("Play");
    if (A.ngames == 0) {
        text(24, 96, "No games yet", 2, C_INK);
        text(24, 128, "Get More installs RepriseOS homebrew and click-wheel", 1, C_MUTED);
        text(24, 144, "games, or drop a .zip / .ipg on the card.", 1, C_MUTED);
        rrect(24, 180, 168, 40, 12, C_ACCENT);
        text(40, 193, "Get More", 2, C_DARK);
        chrome_footer("Select Get More    -    Menu System    -    wheel moves");
        return;
    }
    /* Keep the selection in view; 4 cards of 66 px fit under the header. */
    int rows = 4;
    if (A.sel < A.scroll) A.scroll = A.sel;
    if (A.sel >= A.scroll + rows) A.scroll = A.sel - rows + 1;
    for (int i = 0; i < rows; i++) {
        int gi = A.scroll + i;
        if (gi >= A.ngames) break;
        const struct game *g = &A.games[gi];
        int y = 56 + i * 68;
        int selected = gi == A.sel;
        rrect(20, y, PANEL_W - 40, 60, 14, selected ? C_CARD_HI : C_CARD);
        if (selected) rrect_stroke(20, y, PANEL_W - 40, 60, 14, 2, C_ACCENT);
        draw_game_tile(32, y + 2, g, selected);
        text_fit(100, y + 8, PANEL_W - 140, g->name, 2, C_INK);
        char meta[200];
        if (g->publisher[0])
            snprintf(meta, sizeof meta, "%s%s%s", g->publisher, g->version[0] ? "  -  v" : "", g->version);
        else
            snprintf(meta, sizeof meta, "%s%s", g->version[0] ? "v" : "", g->version);
        text_fit(100, y + 36, PANEL_W - 140, meta, 1, C_MUTED);
    }
    char n[64];
    snprintf(n, sizeof n, "%d game%s", A.ngames, A.ngames == 1 ? "" : "s");
    text(PANEL_W - 20 - text_w(n, 1), 30, n, 1, C_MUTED);
    chrome_footer("Select play    -    Left Extras    -    Right Get More    -    Menu System");
}

static void draw_getmore(void) {
    backdrop();
    chrome_top("Get More");
    char hdr[128];
    if (A.cat_state[0]) snprintf(hdr, sizeof hdr, "%s", A.cat_state);
    else snprintf(hdr, sizeof hdr, "%d items", A.ncat);
    text(24, 52, hdr, 1, C_MUTED);
    int rows = 4;
    int total = A.ncat + 1; /* last row: Install from File */
    if (A.sel < A.scroll) A.scroll = A.sel;
    if (A.sel >= A.scroll + rows) A.scroll = A.sel - rows + 1;
    for (int i = 0; i < rows; i++) {
        int ci = A.scroll + i;
        if (ci >= total) break;
        int y = 70 + i * 62;
        int selected = ci == A.sel;
        rrect(20, y, PANEL_W - 40, 56, 12, selected ? C_CARD_HI : C_CARD);
        if (selected) rrect_stroke(20, y, PANEL_W - 40, 56, 12, 2, C_ACCENT);
        if (ci == A.ncat) {
            text(36, y + 10, "Install from File", 2, C_INK);
            text_fit(36, y + 34, PANEL_W - 96, "Drop a .zip or .ipg in the card's Downloads folder", 1, C_MUTED);
            continue;
        }
        const struct cat_item *it = &A.cat[ci];
        const char *badge = NULL;
        uint16_t badge_c = C_CARD;
        if (!strcmp(it->state, "installed")) { badge = "INSTALLED"; badge_c = C_LINE; }
        else if (!strcmp(it->state, "update")) { badge = "UPDATE"; badge_c = C_WARM; }
        else if (!strcmp(it->state, "staged")) { badge = "STAGED"; badge_c = C_ACCENT; }
        char kindtag[24];
        if (!strcmp(it->kind, "game")) snprintf(kindtag, sizeof kindtag, "GAME");
        else if (!strcmp(it->kind, "app")) snprintf(kindtag, sizeof kindtag, "APP");
        else if (!strcmp(it->kind, "extension")) snprintf(kindtag, sizeof kindtag, "EXT");
        else snprintf(kindtag, sizeof kindtag, "CLASSIC");
        int kw = text_w(kindtag, 1) + 14;
        rrect(32, y + 6, kw, 16, 8, tile_color(it->id));
        text(39, y + 9, kindtag, 1, C_INK);
        char sub[160];
        if (it->bytes > 0)
            snprintf(sub, sizeof sub, "v%s  -  %ld KB", it->version, (it->bytes + 1023) / 1024);
        else
            snprintf(sub, sizeof sub, "v%s", it->version);
        text_fit(32 + kw + 8, y + 9, PANEL_W - 32 - kw - 8 - (badge ? 112 : 20), sub, 1, C_MUTED);
        text_fit(34, y + 26, PANEL_W - 92, it->name, 2, C_INK);
        if (badge) {
            rrect(PANEL_W - 36 - (text_w(badge, 1) + 16), y + 6, text_w(badge, 1) + 16, 16, 8, badge_c);
            text(PANEL_W - 36 - (text_w(badge, 1) + 8), y + 9, badge, 1, badge_c == C_WARM ? C_DARK : C_INK);
        }
    }
    chrome_footer("Select install    -    Right Updates    -    Menu Play    -    wheel moves");
    if (A.status[0]) {
        rrect(20, PANEL_H - 58, PANEL_W - 40, 22, 8, C_CARD);
        text_fit(30, PANEL_H - 53, PANEL_W - 60, A.status, 1, C_MUTED);
    }
}

static void draw_extras(void) {
    backdrop();
    chrome_top("Gaming Extras");
    int rows = 5;
    const char *labels[5] = {
        "Gaming Extras",
        "Pause",
        "Quick Save  ->  Slot 1",
        "Quick Load  <-  Slot 1",
        "Rewind 5 s",
    };
    const char *subs[5] = {
        "Save states, pause and rewind. Applies on the next guest start.",
        "Pause the running game instantly.",
        "Write the whole iPod state to slot 1.",
        "Restore slot 1.",
        "Step back through the last few seconds of play.",
    };
    if (A.sel < 0) A.sel = 0;
    if (A.sel >= rows) A.sel = rows - 1;
    for (int i = 0; i < rows; i++) {
        int y = 52 + i * 50;
        int selected = i == A.sel;
        rrect(20, y, PANEL_W - 40, 46, 12, selected ? C_CARD_HI : C_CARD);
        if (selected) rrect_stroke(20, y, PANEL_W - 40, 46, 12, 2, C_ACCENT);
        text(36, y + 4, labels[i], 2, C_INK);
        text_fit(36, y + 29, PANEL_W - 160, subs[i], 1, C_MUTED);
        if (i == 0) {
            rrect(PANEL_W - 36 - 62, y + 10, 52, 22, 11, A.gx_on ? C_ACCENT : C_DIM);
            text(PANEL_W - 36 - 62 + (A.gx_on ? 8 : 36), y + 16, A.gx_on ? "ON" : "OFF", 1,
                 A.gx_on ? C_DARK : C_INK);
        }
    }
    char st[200];
    snprintf(st, sizeof st, "%s%s%s%s   -   %d slot%s",
             A.gx_paused ? "Paused" : (A.gx_on ? "Ready" : "Off"),
             A.gx_rewind_frames ? "  -  rewind " : "",
             A.gx_rewind_frames ? "" : "", A.gx_last[0] ? "  -  " : "",
             A.gx_slots_n, A.gx_slots_n == 1 ? "" : "s");
    if (A.gx_rewind_frames) {
        char rw[64];
        snprintf(rw, sizeof rw, "%lds", A.gx_rewind_span_ms / 1000);
        snprintf(st, sizeof st, "%s  -  %s rewind  -  %d slot%s",
                 A.gx_paused ? "Paused" : "Ready", rw, A.gx_slots_n,
                 A.gx_slots_n == 1 ? "" : "s");
    }
    text(24, PANEL_H - 44, st, 1, C_MUTED);
    chrome_footer("Select act    -    Menu Play    -    wheel moves");
}

static void draw_updates(void) {
    backdrop();
    chrome_top("Updates");
    text(24, 56, "RepriseOS homebrew catalog", 2, C_INK);
    if (A.cat_state[0]) text_fit(24, 86, PANEL_W - 48, A.cat_state, 1, C_ACCENT);
    if (A.nupd == 0) {
        text(24, 120, "Everything installed is up to date.", 1, C_MUTED);
    } else {
        int rows = 4;
        if (A.sel < A.scroll) A.scroll = A.sel;
        if (A.sel >= A.scroll + rows) A.scroll = A.sel - rows + 1;
        for (int i = 0; i < rows; i++) {
            int ui = A.scroll + i;
            if (ui >= A.nupd) break;
            int y = 112 + i * 48;
            int selected = ui == A.sel;
            rrect(20, y, PANEL_W - 40, 42, 10, selected ? C_CARD_HI : C_CARD);
            if (selected) rrect_stroke(20, y, PANEL_W - 40, 42, 10, 2, C_ACCENT);
            text_fit(34, y + 6, PANEL_W - 120, A.upd[ui].name, 2, C_INK);
            char v[64];
            snprintf(v, sizeof v, "v%s available", A.upd[ui].version);
            text(34, y + 26, v, 1, C_MUTED);
            rrect(PANEL_W - 36 - 62, y + 12, 58, 18, 9, C_WARM);
            text(PANEL_W - 36 - 54, y + 16, "UPDATE", 1, C_DARK);
        }
    }
    chrome_footer("Select update all    -    Menu Play");
}

static void draw_system(void) {
    backdrop();
    chrome_top("System");
    int rows = A.play_mode ? 6 : 5;
    if (A.sel < 0) A.sel = 0;
    if (A.sel >= rows) A.sel = rows - 1;
    int step = rows == 6 ? 44 : 52;
    int rh = rows == 6 ? 40 : 46;
    for (int i = 0; i < rows; i++) {
        int y = 54 + i * step;
        int selected = i == A.sel;
        rrect(20, y, PANEL_W - 40, rh, 12, selected ? C_CARD_HI : C_CARD);
        if (selected) rrect_stroke(20, y, PANEL_W - 40, rh, 12, 2, C_ACCENT);
        if (i == 0) {
            text(34, y + 6, "Emulation mode", 2, C_INK);
            text(34, y + 25, "Performance keeps fast paths; Accurate is stricter.", 1, C_MUTED);
            rrect(PANEL_W - 36 - 118, y + 7, 110, 26, 13, C_ACCENT);
            text(PANEL_W - 36 - 108, y + 15,
                 !strcmp(A.mode, "accurate") ? "ACCURATE" : "PERFORMANCE", 1, C_DARK);
        } else if (i == 1) {
            text(34, y + 6, "Storage", 2, C_INK);
            char sub[300];
            snprintf(sub, sizeof sub, "%s   -   %s", A.drive_scope, A.drive[0] ? A.drive : "app storage");
            text_fit(34, y + 25, PANEL_W - 70, sub, 1, C_MUTED);
        } else if (i == 2) {
            text(34, y + 6, "USB passthrough", 2, C_INK);
            text(34, y + 25, A.cap_usb ? "Ready: the player appears as a USB iPod."
                                       : "Unavailable on this system; the guest still boots.", 1, C_MUTED);
        } else if (i == 3) {
            text(34, y + 6, "FM radio", 2, C_INK);
            text(34, y + 25, A.cap_fm ? "FM hardware present."
                                      : "No FM hardware on this unit; the radio menu is hidden.", 1, C_MUTED);
        } else if (i == 4) {
            text(34, y + 6, "Battery", 2, C_INK);
            text(34, y + 25, "Always on: the player's own battery powers the guest.", 1, C_MUTED);
        } else {
            text(34, y + 6, "Show full firmware", 2, C_INK);
            text(34, y + 25, "Keep the guest UI visible in Play instead of returning on exit.", 1, C_MUTED);
            rrect(PANEL_W - 36 - 68, y + 7, 60, 26, 13, A.expose_firmware ? C_ACCENT : C_CARD_HI);
            text(PANEL_W - 36 - 50, y + 15, A.expose_firmware ? "ON" : "OFF", 1,
                 A.expose_firmware ? C_DARK : C_INK);
        }
    }
    chrome_footer("Select change    -    Menu Play");
}

static void draw_progress(void) {
    backdrop();
    chrome_top("Working");
    text(24, 70, A.prog_title[0] ? A.prog_title : "Installing", 2, C_INK);
    rrect(24, 116, PANEL_W - 48, 18, 9, C_CARD);
    int fillw = (PANEL_W - 48) * (A.prog_pct < 0 ? 0 : A.prog_pct > 100 ? 100 : A.prog_pct) / 100;
    if (fillw > 0) rrect(24, 116, fillw, 18, 9, A.prog_error ? C_RED : C_ACCENT);
    char pct[32];
    snprintf(pct, sizeof pct, "%d%%", A.prog_pct);
    text(PANEL_W - 24 - text_w(pct, 2), 70, pct, 2, A.prog_error ? C_RED : C_ACCENT);
    text_fit(24, 150, PANEL_W - 48, A.prog_note, 1, A.prog_error ? C_RED : C_MUTED);
    if (!A.prog_error && (A.prog_bytes_done >= 0 || A.prog_eta_sec >= 0)) {
        char detail[128] = "";
        size_t off = 0;
        if (A.prog_bytes_done >= 0 && A.prog_bytes_total >= 0) {
            off += (size_t)snprintf(detail + off, sizeof detail - off, "%.1f of %.1f MB",
                                    (double)A.prog_bytes_done / 1048576.0,
                                    (double)A.prog_bytes_total / 1048576.0);
        } else if (A.prog_bytes_done >= 0) {
            off += (size_t)snprintf(detail + off, sizeof detail - off, "%.1f MB",
                                    (double)A.prog_bytes_done / 1048576.0);
        }
        if (A.prog_eta_sec >= 0) {
            int h = A.prog_eta_sec / 3600;
            int m = (A.prog_eta_sec % 3600) / 60;
            int s = A.prog_eta_sec % 60;
            if (off > 0 && off < sizeof detail)
                off += (size_t)snprintf(detail + off, sizeof detail - off, "  -  ");
            if (h > 0) snprintf(detail + off, sizeof detail - off, "%d:%02d:%02d remaining", h, m, s);
            else snprintf(detail + off, sizeof detail - off, "%d:%02d remaining", m, s);
        }
        if (detail[0]) text_fit(24, 166, PANEL_W - 48, detail, 1, C_MUTED);
    }
    if (A.status[0]) text_fit(24, 186, PANEL_W - 48, A.status, 1, A.prog_error ? C_RED : C_WARM);
    chrome_footer("Menu returns to Play    -    working, never a silent stall");
}

static void draw_guest(void) {
    fill(C_BG0);
    if (A.guest_has_frame && (A.guest_visible || !A.play_mode || A.expose_firmware)) {
        int ox = (PANEL_W - GUEST_W) / 2, oy = (PANEL_H - GUEST_H) / 2;
        fill(C_DARK);
        for (int y = 0; y < GUEST_H; y++)
            memcpy(&fb[(oy + y) * PANEL_W + ox], &A.guest[y * GUEST_W], GUEST_W * 2);
        return;
    }
    backdrop();
    text((PANEL_W - text_w("Starting the iPod...", 2)) / 2, 160, "Starting the iPod...", 2, C_INK);
    rrect(PANEL_W / 2 - 40, 196, 80, 4, 2, C_CARD);
    rrect(PANEL_W / 2 - 40, 196, 34, 4, 2, C_ACCENT);
}

static void draw(void) {
    switch (A.screen) {
    case SC_SPLASH: draw_splash(); break;
    case SC_ONBOARD: draw_onboard(); break;
    case SC_PLAY: draw_play(); break;
    case SC_GETMORE: draw_getmore(); break;
    case SC_EXTRAS: draw_extras(); break;
    case SC_UPDATES: draw_updates(); break;
    case SC_SYSTEM: draw_system(); break;
    case SC_PROGRESS: draw_progress(); break;
    case SC_GUEST: draw_guest(); break;
    }
}

static void shot_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6\n%d %d\n255\n", PANEL_W, PANEL_H);
    for (int i = 0; i < PANEL_W * PANEL_H; i++) {
        uint16_t c = fb[i];
        unsigned r = ((c >> 11) & 31) * 255 / 31;
        unsigned g = ((c >> 5) & 63) * 255 / 63;
        unsigned b = (c & 31) * 255 / 31;
        fputc((int)r, f); fputc((int)g, f); fputc((int)b, f);
    }
    fclose(f);
}

/* ---------- interaction ---------- */

static void go(enum screen s) {
    A.screen = s;
    A.sel = 0;
    A.scroll = 0;
    if (s == SC_ONBOARD) A.onboard_sel = 0;
}

static void open_updates(void) {
    go(SC_UPDATES);
    snprintf(A.prog_note, sizeof A.prog_note, "%s", "refreshing catalog");
    run_ctl("--catalog-refresh", NULL, NULL);
    load_updates();
}

static void stage_and_apply(const char *kind, const char *id, const char *name) {
    A.prog_pct = 0; A.prog_error = 0;
    snprintf(A.prog_title, sizeof A.prog_title, "Installing %s", name);
    snprintf(A.prog_note, sizeof A.prog_note, "%s", "preparing");
    if (kind) {
        if (run_ctl("--stage", kind, id) != 0) {
            A.prog_error = 1;
            snprintf(A.prog_note, sizeof A.prog_note, "download failed");
            go(SC_PROGRESS);
            return;
        }
    }
    snprintf(A.prog_note, sizeof A.prog_note, "%s", "applying to the drive");
    A.prog_pct = 70;
    if (A.drive && *A.drive) run_ctl("--apply", A.drive, NULL);
    if (!A.prog_error) {
        A.prog_pct = 100;
        snprintf(A.prog_note, sizeof A.prog_note, "%s", "installed");
        snprintf(A.status, sizeof A.status, "%s installed", name);
    }
    go(SC_PROGRESS);
}

static int select_from_file(void) {
    if (!A.drive || !*A.drive) return 0;
    char dir[600];
    const char *cands[3] = {"", "/Downloads", ""};
    for (int i = 0; i < 2; i++) {
        snprintf(dir, sizeof dir, "%s%s", A.drive, cands[i]);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d))) {
            size_t n = strlen(de->d_name);
            if (n > 4 && (!strcasecmp(de->d_name + n - 4, ".zip") || !strcasecmp(de->d_name + n - 4, ".ipg"))) {
                char p[900];
                snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
                closedir(d);
                snprintf(A.prog_title, sizeof A.prog_title, "Installing %s", de->d_name);
                A.prog_pct = 30; A.prog_error = 0;
                snprintf(A.prog_note, sizeof A.prog_note, "%s", "checking the file");
                if (run_ctl("--install-file", p, NULL) == 0) {
                    A.prog_pct = 70;
                    if (A.drive && *A.drive) run_ctl("--apply", A.drive, NULL);
                    A.prog_pct = 100;
                    snprintf(A.prog_note, sizeof A.prog_note, "%s", "installed");
                } else {
                    A.prog_error = 1;
                }
                go(SC_PROGRESS);
                return 1;
            }
        }
        closedir(d);
    }
    snprintf(A.status, sizeof A.status, "No .zip or .ipg in the drive's Downloads folder");
    return 0;
}

static void key_select(void) {
    switch (A.screen) {
    case SC_SPLASH:
        go(SC_PLAY);
        break;
    case SC_ONBOARD:
        if (A.onboard_sel == 0) save_storage_choice("sd-root", "");
        else if (A.onboard_sel == 1) {
            const char *sd = getenv("VPOD_SD_ROOT") ? getenv("VPOD_SD_ROOT") : "/media/sd";
            char loc[400];
            snprintf(loc, sizeof loc, "%s/vpod", sd);
            mkdirs(loc);
            save_storage_choice("sd-folder", loc);
        } else save_storage_choice("folder", "");
        snprintf(A.status, sizeof A.status, "%s", "Storage saved. Starting vPod.");
        go(SC_PLAY);
        break;
    case SC_PLAY:
        if (A.ngames == 0) { go(SC_GETMORE); load_catalog(); break; }
        if (A.sel < A.ngames) {
            const struct game *g = &A.games[A.sel];
            write_play_request(g->id);
            char made[128];
            snprintf(made, sizeof made, "Launching %s", g->name);
            snprintf(A.status, sizeof A.status, "%s", made);
            snprintf(A.prog_title, sizeof A.prog_title, "%s", made);
            A.guest_has_frame = 0;
            A.guest_life = 0;
            A.clicker_on = 1;
            A.guest_visible = 0;
            go(SC_GUEST);
        }
        break;
    case SC_GETMORE:
        if (A.sel == A.ncat) { select_from_file(); break; }
        if (A.sel >= 0 && A.sel < A.ncat) {
            const struct cat_item *it = &A.cat[A.sel];
            stage_and_apply(it->kind, it->id, it->name);
            load_catalog();
        }
        break;
    case SC_EXTRAS:
        if (A.sel == 0) set_gx_on(!A.gx_on);
        else if (A.sel == 1) { gx_send(A.gx_paused ? "resume" : "pause", NULL); A.gx_paused = !A.gx_paused; }
        else if (A.sel == 2) { gx_send("save", "slot1"); snprintf(A.status, sizeof A.status, "Saved slot 1"); }
        else if (A.sel == 3) { gx_send("load", "slot1"); snprintf(A.status, sizeof A.status, "Loaded slot 1"); }
        else if (A.sel == 4) { gx_send("rewind", "back"); snprintf(A.status, sizeof A.status, "Stepped back 5 s"); }
        load_gx();
        break;
    case SC_UPDATES:
        if (A.nupd > 0) {
            A.prog_pct = 0; A.prog_error = 0;
            snprintf(A.prog_title, sizeof A.prog_title, "Updating %d item%s", A.nupd, A.nupd == 1 ? "" : "s");
            snprintf(A.prog_note, sizeof A.prog_note, "%s", "staging updates");
            run_ctl("--update-all", NULL, NULL);
            A.prog_pct = 70;
            if (A.drive && *A.drive) run_ctl("--apply", A.drive, NULL);
            A.prog_pct = 100;
            snprintf(A.prog_note, sizeof A.prog_note, "%s", "up to date");
            go(SC_PROGRESS);
        }
        break;
    case SC_SYSTEM:
        if (A.sel == 0) {
            snprintf(A.mode, sizeof A.mode, "%s", !strcmp(A.mode, "accurate") ? "performance" : "accurate");
            char p[600];
            snprintf(p, sizeof p, "%s/mode", A.state_dir);
            write_file(p, !strcmp(A.mode, "accurate") ? "accurate\n" : "performance\n");
        } else if (A.play_mode && A.sel == 5) {
            A.expose_firmware = !A.expose_firmware;
            char p[600];
            snprintf(p, sizeof p, "%s/expose_firmware", A.state_dir);
            write_file(p, A.expose_firmware ? "1\n" : "0\n");
        }
        break;
    case SC_PROGRESS:
        go(SC_PLAY);
        load_games();
        break;
    case SC_GUEST:
        break;
    }
}

static void key_menu(void) {
    switch (A.screen) {
    case SC_SPLASH: go(SC_PLAY); break;
    case SC_ONBOARD: go(SC_PLAY); break;
    case SC_PLAY: go(SC_SYSTEM); break;
    case SC_GETMORE: go(SC_PLAY); load_games(); break;
    case SC_EXTRAS: go(SC_PLAY); break;
    case SC_UPDATES: go(SC_PLAY); break;
    case SC_SYSTEM: go(SC_PLAY); break;
    case SC_PROGRESS: go(SC_PLAY); load_games(); break;
    case SC_GUEST: A.guest_visible = 0; go(SC_PLAY); load_games(); break;
    }
}

static void move_sel(int delta) {
    int n = 0;
    switch (A.screen) {
    case SC_ONBOARD: n = 3; if (A.sel) {} A.onboard_sel = (A.onboard_sel + delta + n) % n; break;
    case SC_PLAY: n = A.ngames > 0 ? A.ngames : 1;
        if (A.ngames > 0) A.sel = (A.sel + delta + n) % n; break;
    case SC_GETMORE: n = A.ncat + 1; A.sel = (A.sel + delta + n) % n; break;
    case SC_EXTRAS: n = 5; A.sel = (A.sel + delta + n) % n; break;
    case SC_UPDATES: if (A.nupd > 0) { n = A.nupd; A.sel = (A.sel + delta + n) % n; } break;
    case SC_SYSTEM: n = A.play_mode ? 6 : 5; A.sel = (A.sel + delta + n) % n; break;
    default: break;
    }
}

static void key_right(void) {
    if (A.screen == SC_PLAY) { go(SC_GETMORE); load_catalog(); }
    else if (A.screen == SC_GETMORE) open_updates();
}

static void key_left(void) {
    if (A.screen == SC_PLAY) { go(SC_EXTRAS); load_gx(); }
    else if (A.screen == SC_GETMORE || A.screen == SC_UPDATES) { go(SC_PLAY); load_games(); }
}

/* Process one shared key byte. Returns 1 when the guest should also see it. */
static int feed_key(unsigned char c, int to_guest) {
    if (A.screen == SC_GUEST && to_guest && A.guest_visible) return 1;
    switch (c) {
    case 'q': if (A.screen == SC_ONBOARD) A.onboard_sel = (A.onboard_sel + 2) % 3; else move_sel(-1); break;
    case 'e': if (A.screen == SC_ONBOARD) A.onboard_sel = (A.onboard_sel + 1) % 3; else move_sel(+1); break;
    case '\n': case '\r': case ' ': key_select(); break;
    case 'M': case 'm': key_menu(); break;
    case 'F': key_right(); break;
    case 'B': key_left(); break;
    case 'H': load_gx(); break;
    default: break;
    }
    return 0;
}

/* ---------- guest frames (runner child) ---------- */

static void parse_stream(const unsigned char *buf, size_t n, size_t *carry,
                         unsigned char *hold) {
    /* Append to hold, consume complete 16-byte-header messages. */
    static unsigned char acc[16 + GUEST_W * GUEST_H * 2 + 4096];
    static size_t have = 0;
    (void)carry;
    if (have + n > sizeof acc) have = 0;
    memcpy(acc + have, buf, n);
    have += n;
    size_t off = 0;
    while (have - off >= 16) {
        const unsigned char *h = acc + off;
        if (!memcmp(h, "IPF1", 4)) {
            unsigned w = h[4] | (h[5] << 8), ht = h[6] | (h[7] << 8);
            size_t total = 16 + (size_t)w * ht * 2;
            if (w != GUEST_W || ht != GUEST_H) { off = have; break; }
            if (have - off < total) break;
            memcpy(A.guest, h + 16, GUEST_W * GUEST_H * 2);
            A.guest_has_frame = 1;
            A.seq = (long)(h[8] | (h[9] << 8) | (h[10] << 16) | ((long)h[11] << 24));
            if (getenv("Y2PANEL_DEBUG")) fprintf(stderr, "panel: guest frame %ld\n", A.seq);
            off += total;
        } else if (!memcmp(h, "IPE1", 4)) {
            unsigned kind = h[4] | (h[5] << 8);
            unsigned val = h[8] | (h[9] << 8) | (h[10] << 16);
            if (getenv("Y2PANEL_DEBUG")) fprintf(stderr, "panel: event kind %u value %u\n", kind, val);
            if (kind == 7) { /* GAME_LIFE: 1 while a game runs, 0 when it exits */
                A.guest_life = (int)val;
                if (val == 1) { A.guest_visible = 1; A.screen = SC_GUEST; }
                else if (val == 0) {
                    A.guest_visible = 0;
                    if (A.screen == SC_GUEST && !A.expose_firmware) { go(SC_PLAY); load_games(); }
                }
            } else if (kind == 8) { /* CLICKER: 0 silences wheel haptics/ring drag */
                A.clicker_on = val ? 1 : 0;
            }
            off += 16;
        } else {
            off += 1;
        }
    }
    if (off > 0) {
        memmove(acc, acc + off, have - off);
        have -= off;
    }
    (void)hold;
}

static void write_fb(const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    ssize_t unused = write(fd, fb, sizeof fb);
    (void)unused;
    close(fd);
}

static void init_screen(const char *name) {
    if (!strcmp(name, "splash")) A.screen = SC_SPLASH;
    else if (!strcmp(name, "onboard")) A.screen = SC_ONBOARD;
    else if (!strcmp(name, "play")) A.screen = SC_PLAY;
    else if (!strcmp(name, "get-more")) A.screen = SC_GETMORE;
    else if (!strcmp(name, "extras")) A.screen = SC_EXTRAS;
    else if (!strcmp(name, "updates")) A.screen = SC_UPDATES;
    else if (!strcmp(name, "system")) A.screen = SC_SYSTEM;
    else if (!strcmp(name, "progress")) A.screen = SC_PROGRESS;
    else if (!strcmp(name, "guest")) A.screen = SC_GUEST;
    else { fprintf(stderr, "unknown screen: %s\n", name); exit(2); }
}

int main(int argc, char **argv) {
    const char *shot = NULL, *fbpath = NULL, *initial = "play";
    const char *runner = NULL, *fifo = NULL;
    const char *game = NULL;
    int guest_mode = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fbpath = argv[++i];
        else if (!strcmp(argv[i], "--screen") && i + 1 < argc) initial = argv[++i];
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) A.state_dir = argv[++i];
        else if (!strcmp(argv[i], "--drive") && i + 1 < argc) A.drive = argv[++i];
        else if (!strcmp(argv[i], "--ctl") && i + 1 < argc) A.ctl = argv[++i];
        else if (!strcmp(argv[i], "--tmp") && i + 1 < argc) A.tmp = argv[++i];
        else if (!strcmp(argv[i], "--gx") && i + 1 < argc) A.gx_on = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--runner") && i + 1 < argc) runner = argv[++i];
        else if (!strcmp(argv[i], "--guest-fifo") && i + 1 < argc) fifo = argv[++i];
        else if (!strcmp(argv[i], "--play") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--guest")) guest_mode = 1;
        else if (!strcmp(argv[i], "--help")) {
            printf("vpod-y2reborn-panel [--screen splash|onboard|play|get-more|extras|updates|system|progress|guest]\n"
                   "  [--state DIR] [--drive DIR] [--ctl PATH] [--tmp DIR]\n"
                   "  [--shot FILE.ppm] [--fb FILE] [--runner CMD] [--guest-fifo PATH] [--play GAME]\n");
            return 0;
        } else {
            fprintf(stderr, "vpod-y2reborn-panel: unknown argument: %s\n", argv[i]);
            return 2;
        }
    }
    app_paths();
    A.clicker_on = 1;
    A.prog_bytes_done = -1;
    A.prog_bytes_total = -1;
    A.prog_eta_sec = -1;
    A.play_mode = (getenv("VPOD_PLAY") && strcmp(getenv("VPOD_PLAY"), "1") == 0) ? 1 : 0;
    load_games();
    load_gx();
    A.mode[0] = 0;
    snprintf(A.mode, sizeof A.mode, "%s", getenv("VPOD_EMU_MODE") ? getenv("VPOD_EMU_MODE") : "performance");
    {
        char mp[600];
        snprintf(mp, sizeof mp, "%s/mode", A.state_dir);
        char *m = read_all(mp);
        if (m) { snprintf(A.mode, sizeof A.mode, "%s", trim(m)); free(m); }
        snprintf(mp, sizeof mp, "%s/expose_firmware", A.state_dir);
        char *ef = read_all(mp);
        if (ef) { A.expose_firmware = (trim(ef)[0] == '1'); free(ef); }
    }
    init_screen(initial);
    if (A.screen == SC_GETMORE) load_catalog();
    if (A.screen == SC_UPDATES) { load_updates(); }
    if (A.screen == SC_GUEST) {
        A.guest_visible = guest_mode;
    }
    if (game) {
        write_play_request(game);
        A.play_mode = 1;
        A.guest_visible = 0;
        A.guest_has_frame = 0;
        A.guest_life = 0;
        A.screen = SC_GUEST;
    }

    if (shot) {
        /* Drive the UI with key bytes from stdin (if any), then capture. */
        unsigned char c;
        while (read(0, &c, 1) == 1) feed_key(c, 0);
        draw();
        shot_ppm(shot);
        return 0;
    }

    int runner_in = -1;
    pid_t runner_pid = -1;
    if (runner && *runner) {
        int pfd[2];
        if (pipe(pfd) == 0) {
            runner_pid = fork();
            if (runner_pid == 0) {
                dup2(pfd[0], 0);
                close(pfd[0]);
                close(pfd[1]);
                execl("/bin/sh", "sh", "-c", runner, (char *)NULL);
                _exit(127);
            }
            close(pfd[0]);
            runner_in = pfd[1];
        }
    }
    int fifo_fd = -1;
    const char *fp = fifo ? fifo : (getenv("FRAMES_FIFO") ? getenv("FRAMES_FIFO") : NULL);
    if (fp) {
        struct timespec ts = {0, 100000000};
        for (int i = 0; i < 100 && fifo_fd < 0; i++) {
            fifo_fd = open(fp, O_RDONLY | O_NONBLOCK);
            if (fifo_fd >= 0) {
                /* The runner recreates the pipe at every boot: if the path was
                 * replaced after our open, drop this handle and retry. */
                struct stat a, b;
                if (fstat(fifo_fd, &a) == 0 && stat(fp, &b) == 0 && a.st_ino != b.st_ino) {
                    close(fifo_fd);
                    fifo_fd = -1;
                }
            }
            if (fifo_fd < 0) nanosleep(&ts, NULL);
        }
    }
    if (getenv("Y2PANEL_DEBUG")) fprintf(stderr, "panel: runner %d fifo %d\n", (int)runner_pid, fifo_fd);
    draw();
    if (fbpath) write_fb(fbpath);
    for (;;) {
        struct pollfd pfds[2];
        int nf = 0;
        pfds[nf].fd = 0; pfds[nf].events = POLLIN; nf++;
        if (fifo_fd >= 0) { pfds[nf].fd = fifo_fd; pfds[nf].events = POLLIN; nf++; }
        int ready = poll(pfds, (nfds_t)nf, 250);
        if (ready > 0) {
            if (pfds[0].revents & (POLLIN | POLLHUP)) {
                unsigned char c;
                ssize_t got = read(0, &c, 1);
                if (got == 0) {
                    if (getenv("Y2PANEL_DEBUG")) fprintf(stderr, "panel: keys closed\n");
                    break;                     /* keys closed: leave the panel */
                }
                if (got == 1) {
                    int forward = feed_key(c, 1);
                    if (forward && runner_in >= 0) {
                        ssize_t unused = write(runner_in, &c, 1);
                        (void)unused;
                    }
                }
            }
            if (nf > 1 && (pfds[1].revents & (POLLIN | POLLHUP))) {
                unsigned char buf[8192];
                ssize_t got = read(fifo_fd, buf, sizeof buf);
                if (getenv("Y2PANEL_DEBUG")) fprintf(stderr, "panel: fifo read %ld revents %d\n", (long)got, pfds[1].revents);
                if (got > 0) parse_stream(buf, (size_t)got, NULL, NULL);
                /* A non-blocking FIFO read of 0 means "no writer yet": keep
                 * waiting for the runner instead of closing the stream. */
            }
        }
        if (runner_pid > 0) {
            int st;
            if (waitpid(runner_pid, &st, WNOHANG) == runner_pid) {
                if (A.screen == SC_GUEST) { go(SC_PLAY); load_games(); }
                runner_pid = -1;
            }
        }
        draw();
        if (fbpath) write_fb(fbpath);
    }
    if (runner_pid > 0) {
        kill(runner_pid, SIGTERM);
        waitpid(runner_pid, NULL, 0);
    }
    draw();
    if (fbpath) write_fb(fbpath);
    return 0;
}
