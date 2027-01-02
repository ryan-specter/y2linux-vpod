/* Portable host input and toolbar logic for the vPod Windows host. */
#include "vpod_input.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VPOD_PI 3.14159265358979323846

#ifdef _WIN32
#include <windows.h>
static int replace_file(const char *from, const char *to) {
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
}
#else
static int replace_file(const char *from, const char *to) {
    return rename(from, to);
}
#endif

int vpod_wheel_wire_pos(int raw96) {
    int r = ((raw96 % 96) + 96) % 96;
    return ((r * 5 + 3) / 4) % 120;
}

int vpod_wheel_raw96_from_xy(double dx, double dy) {
    double cw = atan2(dx, -dy) * 180.0 / VPOD_PI;
    if (cw < 0) cw += 360.0;
    int r = (int)(cw / 3.75);
    if (r >= 96) r = 95;
    return r;
}

int vpod_wheel_sector_from_xy(double dx, double dy) {
    double deg = atan2(dy, dx) * 180.0 / VPOD_PI;
    if (deg >= -135.0 && deg < -45.0) return 1; /* Menu */
    if (deg >= -45.0  && deg < 45.0)  return 2; /* Next */
    if (deg >= 45.0   && deg < 135.0) return 3; /* Play */
    return 4;                                   /* Prev */
}

static double normalize_angle(double a) {
    while (a > VPOD_PI) a -= 2.0 * VPOD_PI;
    while (a < -VPOD_PI) a += 2.0 * VPOD_PI;
    return a;
}

void vpod_vwheel_reset(VpodVirtualWheel *w) {
    memset(w, 0, sizeof *w);
}

void vpod_trackpad_map(double nx, double ny, double aspect,
                       double *qx, double *qy, int *on_center, int *sector) {
    double ar = aspect > 0.1 ? aspect : 1.6;
    double u = (nx - 0.5) * ar;
    double v = (ny - 0.5);
    double half_min = 0.49 * (ar < 1.0 ? ar : 1.0);
    *qx = u / half_min;
    *qy = v / half_min;
    double d = hypot(*qx, *qy);
    *on_center = d <= 0.36;
    *sector = *on_center ? 0 : vpod_wheel_sector_from_xy(*qx, *qy);
}

static int vwheel_accumulate(VpodVirtualWheel *w, double angle, VpodInputAction *out) {
    double delta = normalize_angle(angle - w->last_angle);
    if (fabs(delta) <= VPOD_PI / 2.0) w->accum += delta * 180.0 / VPOD_PI;
    const double step = 3.75;
    int n = 0;
    while (fabs(w->accum) >= step && n < 24) {
        int dir = w->accum > 0 ? 1 : -1;
        w->accum -= (double)dir * step;
        w->raw96 = ((w->raw96 + dir) % 96 + 96) % 96;
        out[n].kind = VPOD_ACT_TOUCH_POS;
        out[n].value = vpod_wheel_wire_pos(w->raw96);
        n++;
    }
    w->last_angle = angle;
    return n;
}

int vpod_trackpad_contact_down(VpodVirtualWheel *w, double nx, double ny,
                               double aspect, VpodInputAction *out) {
    vpod_vwheel_reset(w);
    double qx, qy;
    int oc, sec;
    vpod_trackpad_map(nx, ny, aspect, &qx, &qy, &oc, &sec);
    w->active = 1;
    w->on_center = oc;
    w->sector = sec;
    w->last_angle = atan2(qy, qx);
    if (oc) { w->ring_active = 0; return 0; }
    w->raw96 = vpod_wheel_raw96_from_xy(qx, qy);
    w->ring_active = 1;
    out[0].kind = VPOD_ACT_TOUCH_POS;
    out[0].value = vpod_wheel_wire_pos(w->raw96);
    return 1;
}

int vpod_trackpad_contact_move(VpodVirtualWheel *w, double nx, double ny,
                               double aspect, VpodInputAction *out) {
    if (!w->active) return 0;
    double qx, qy;
    int oc, sec;
    vpod_trackpad_map(nx, ny, aspect, &qx, &qy, &oc, &sec);
    w->on_center = oc;
    w->sector = sec;
    int n = 0;
    if (oc) {
        if (w->ring_active) {
            out[n].kind = VPOD_ACT_TOUCH_LIFT; out[n].value = 0; n++;
            w->ring_active = 0;
        }
        w->last_angle = atan2(qy, qx);
        w->accum = 0;
        return n;
    }
    double angle = atan2(qy, qx);
    if (!w->ring_active) {
        w->ring_active = 1;
        w->raw96 = vpod_wheel_raw96_from_xy(qx, qy);
        out[n].kind = VPOD_ACT_TOUCH_POS;
        out[n].value = vpod_wheel_wire_pos(w->raw96);
        n++;
        w->last_angle = angle;
        w->accum = 0;
        return n;
    }
    n += vwheel_accumulate(w, angle, out + n);
    if (n > 0) w->moved = 1;
    return n;
}

int vpod_trackpad_contact_up(VpodVirtualWheel *w, VpodInputAction *out) {
    if (!w->active) return 0;
    int n = 0;
    if (w->ring_active) {
        out[n].kind = VPOD_ACT_TOUCH_LIFT; out[n].value = 0; n++;
        w->ring_active = 0;
    }
    if (!w->moved) {
        if (w->on_center) {
            out[n].kind = VPOD_ACT_SELECT; out[n].value = 0; n++;
        } else if (w->sector >= 1 && w->sector <= 4) {
            out[n].kind = VPOD_ACT_SECTOR; out[n].value = w->sector; n++;
        }
    }
    w->active = 0;
    return n;
}

void vpod_vwheel_relative_begin(VpodVirtualWheel *w) {
    vpod_vwheel_reset(w);
    w->active = 1;
    w->on_center = 1;
}

int vpod_vwheel_relative_move(VpodVirtualWheel *w, double dx, double dy,
                              VpodInputAction *out) {
    if (!w->active) return 0;
    w->vx += dx;
    w->vy += dy;
    double r = hypot(w->vx, w->vy);
    const double radius = 70.0;
    if (r > radius) { w->vx *= radius / r; w->vy *= radius / r; r = radius; }
    int oc = r <= 22.0;
    w->on_center = oc;
    w->sector = oc ? 0 : vpod_wheel_sector_from_xy(w->vx, w->vy);
    int n = 0;
    if (r < 1.0) { w->last_angle = 0.0; return 0; }
    double angle = atan2(w->vy, w->vx);
    if (oc) {
        if (w->ring_active) {
            out[n].kind = VPOD_ACT_TOUCH_LIFT; out[n].value = 0; n++;
            w->ring_active = 0;
        }
        w->last_angle = angle;
        w->accum = 0;
        return n;
    }
    if (!w->ring_active) {
        w->ring_active = 1;
        w->raw96 = vpod_wheel_raw96_from_xy(w->vx, w->vy);
        out[n].kind = VPOD_ACT_TOUCH_POS;
        out[n].value = vpod_wheel_wire_pos(w->raw96);
        n++;
        w->last_angle = angle;
        w->accum = 0;
        return n;
    }
    n += vwheel_accumulate(w, angle, out + n);
    return n;
}

void vpod_vwheel_press(VpodVirtualWheel *w) {
    if (!w->active) return;
    w->click_on_center = w->on_center;
    w->click_sector = w->sector;
}

int vpod_vwheel_release(VpodVirtualWheel *w, VpodInputAction *out) {
    if (!w->active) return 0;
    int n = 0;
    if (w->ring_active) {
        out[n].kind = VPOD_ACT_TOUCH_LIFT; out[n].value = 0; n++;
        w->ring_active = 0;
    }
    if (w->click_on_center) {
        out[n].kind = VPOD_ACT_SELECT; out[n].value = 0; n++;
    } else if (w->click_sector >= 1 && w->click_sector <= 4) {
        out[n].kind = VPOD_ACT_SECTOR; out[n].value = w->click_sector; n++;
    }
    w->click_on_center = 0;
    w->click_sector = 0;
    return n;
}

void vpod_press_down(VpodPressDrag *p, int x, int y) {
    p->active = 1;
    p->moved = 0;
    p->down_x = x;
    p->down_y = y;
}

/* Returns 1 the first time the pointer crosses the drag threshold. */
int vpod_press_move(VpodPressDrag *p, int x, int y) {
    if (!p->active || p->moved) return 0;
    if (abs(x - p->down_x) + abs(y - p->down_y) < VPOD_DRAG_THRESHOLD) return 0;
    p->moved = 1;
    return 1;
}

/* Returns 1 when the press ended without dragging: a click. */
int vpod_press_up(VpodPressDrag *p) {
    int click = p->active && !p->moved;
    p->active = 0;
    p->moved = 0;
    return click;
}

void vpod_press_reset(VpodPressDrag *p) {
    p->active = 0;
    p->moved = 0;
}

void vpod_toolbar_layout(VpodToolbar *t, int win_w, int sys_text_w, int plus_supported) {
    const int y = 13, bh = 30, gap = 3;
    memset(t, 0, sizeof *t);
    t->toolbar = (VpodRect){ 10, 8, win_w - 20, 40 };
    t->hold = (VpodRect){ 12, y, 80, bh };
    int right = win_w - 12;
    t->close = (VpodRect){ right - 20, y, 20, bh };
    int x = t->close.x - gap;
    t->settings = (VpodRect){ x - 20, y, 20, bh };
    x = t->settings.x - gap;
    t->battery = (VpodRect){ x - 42, y, 42, bh };
    x = t->battery.x - gap;
    int vol_w = 16 + 28 + 2;
    int vol_x = x - vol_w;
    t->mute = (VpodRect){ vol_x, y, 16, bh };
    t->vol_track = (VpodRect){ vol_x + 16, y + 12, 28, 6 };
    x = vol_x - gap;
    if (plus_supported) {
        t->plus = (VpodRect){ x - 20, y, 20, bh };
        t->plus_visible = 1;
        x = t->plus.x - gap;
    }
    int sw = sys_text_w + 14;
    if (sw < 118) sw = 118;
    int left = t->hold.x + t->hold.w + gap;
    int avail = x - left;
    if (sw > avail) sw = avail;
    if (sw < 40) sw = 40;
    t->sys = (VpodRect){ left + (avail - sw) / 2, y, sw, bh };
}

void vpod_sys_label(char *buf, size_t cap, const char *sys_name, int accurate, int capture) {
    if (capture) snprintf(buf, cap, "Press any key to release");
    else if (accurate) snprintf(buf, cap, "%s \xC2\xB7 Acc", sys_name ? sys_name : "");
    else snprintf(buf, cap, "%s", sys_name ? sys_name : "");
}

void vpod_battery_label(char *buf, size_t cap, int passthrough, int present, int percent) {
    if (!passthrough) snprintf(buf, cap, "OFF");
    else if (!present) snprintf(buf, cap, "AC");
    else snprintf(buf, cap, "%d%%", percent);
}

static void copy_field(char *dst, size_t cap, const char *src) {
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int gm_ieq(const char *a, const char *b) {
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

/* Y2-only and host-provided extensions the Windows Get More catalog hides. */
int vpod_get_more_excluded(const char *id) {
    static const char *const excluded[] = {
        "wifi", "bluetooth", "y2-radio", "y2-tvout", "usb-sync-charge",
        "youtube-music", "power-off", "reprise-update", "ext-diag",
        "extension-manager", "voice-memos", "usb-debug", "iap-auth-bypass",
        "battery-percentage", NULL
    };
    if (!id || !*id) return 0;
    for (int i = 0; excluded[i]; i++)
        if (gm_ieq(id, excluded[i])) return 1;
    return 0;
}

/* Rows from vpod-install-ctl --list all: kind, id, name, version, bytes,
 * state, one per line. Y2-only and host-provided ids are left out. */
int vpod_get_more_parse(const char *tsv, VpodGetMoreRow *rows, int max_rows) {
    if (!tsv || !rows || max_rows <= 0) return 0;
    int count = 0;
    const char *p = tsv;
    while (*p && count < max_rows) {
        const char *eol = strpbrk(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > 0 && len < 400) {
            char line[512];
            memcpy(line, p, len);
            line[len] = '\0';
            char *f[6];
            int nf = 0;
            char *q = line;
            f[nf++] = q;
            while (*q && nf < 6) {
                if (*q == '\t') { *q = 0; f[nf++] = q + 1; }
                q++;
            }
            if (nf == 6 && f[0][0] && f[1][0] && !vpod_get_more_excluded(f[1])) {
                copy_field(rows[count].kind, sizeof rows[count].kind, f[0]);
                copy_field(rows[count].id, sizeof rows[count].id, f[1]);
                copy_field(rows[count].name, sizeof rows[count].name, f[2]);
                copy_field(rows[count].version, sizeof rows[count].version, f[3]);
                copy_field(rows[count].state, sizeof rows[count].state, f[5]);
                rows[count].bytes = atoll(f[4]);
                count++;
            }
        }
        if (!eol) break;
        p = eol;
        while (*p == '\r' || *p == '\n') p++;
    }
    return count;
}

static int settings_scan(const char *path, const char *key, char *out, size_t cap) {
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) return 0;
    char line[256];
    size_t kl = strlen(key);
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
            const char *v = line + kl + 1;
            while (*v == ' ' || *v == '\t') v++;
            size_t n = strlen(v);
            while (n > 0 && (v[n - 1] == '\n' || v[n - 1] == '\r' || v[n - 1] == ' ')) n--;
            if (n >= cap) n = cap - 1;
            memcpy(out, v, n);
            out[n] = '\0';
            found = 1;
        }
    }
    fclose(f);
    return found;
}

int vpod_settings_get_bool(const char *path, const char *key, int def) {
    char v[64];
    if (!settings_scan(path, key, v, sizeof v)) return def;
    if (v[0] == '0' || v[0] == 'f' || v[0] == 'F' || v[0] == 'n' || v[0] == 'N') return 0;
    if (v[0] == '1' || v[0] == 't' || v[0] == 'T' || v[0] == 'y' || v[0] == 'Y') return 1;
    return def;
}

int vpod_settings_get_int(const char *path, const char *key, int def) {
    char v[64];
    if (!settings_scan(path, key, v, sizeof v)) return def;
    char *end = NULL;
    long n = strtol(v, &end, 10);
    if (end == v) return def;
    return (int)n;
}

static int settings_write(const char *path, const char *key, const char *val) {
    if (!path || !*path) return -1;
    char tmp[1300], line[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *out = fopen(tmp, "wb");
    if (!out) return -1;
    FILE *in = fopen(path, "rb");
    size_t kl = strlen(key);
    if (in) {
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, key, kl) == 0 && line[kl] == '=') continue;
            fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "%s=%s\n", key, val);
    int ok = (fclose(out) == 0);
    if (!ok || replace_file(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

int vpod_settings_set_bool(const char *path, const char *key, int val) {
    return settings_write(path, key, val ? "1" : "0");
}

int vpod_settings_set_int(const char *path, const char *key, int val) {
    char v[16];
    snprintf(v, sizeof v, "%d", val);
    return settings_write(path, key, v);
}

/* Homebrew items the catalog reports as having a newer version installed
 * (C11 update-available rows). */
int vpod_get_more_update_count(const VpodGetMoreRow *rows, int count) {
    int n = 0;
    for (int i = 0; i < count; i++)
        if (strcmp(rows[i].state, "update") == 0) n++;
    return n;
}

static int gp_push(VpodGamepadAction *out, int n, int max_out, int kind, int value) {
    if (n < max_out) {
        out[n].kind = kind;
        out[n].value = value;
        return n + 1;
    }
    return n;
}

/* Map an XInput snapshot into runner key bytes and host actions. Edges are
 * tracked in st so repeated polls do not spam held buttons. */
int vpod_gamepad_step(VpodGamepadState *st, unsigned buttons,
                      unsigned char lt, short rx, short ry,
                      VpodGamepadAction *out, int max_out) {
    if (!st || !out || max_out <= 0) return 0;
    unsigned prev = st->prev_buttons;
    unsigned down = buttons & ~prev;
    unsigned up   = prev & ~buttons;
    int n = 0;

    if (down & VPOD_PAD_A) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, '\n');
    if (up   & VPOD_PAD_A) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 0);
    if (down & VPOD_PAD_B) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'M');
    if (up   & VPOD_PAD_B) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'm');
    if (down & (VPOD_PAD_X | VPOD_PAD_Y)) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'P');
    if ((up & (VPOD_PAD_X | VPOD_PAD_Y)) && !(buttons & (VPOD_PAD_X | VPOD_PAD_Y)))
        n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'p');

    if (down & (VPOD_PAD_DPAD_UP | VPOD_PAD_LB))   n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'q');
    if (down & (VPOD_PAD_DPAD_DOWN | VPOD_PAD_RB)) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'e');
    if (down & VPOD_PAD_DPAD_LEFT)  n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'B');
    if (up   & VPOD_PAD_DPAD_LEFT)  n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'b');
    if (down & VPOD_PAD_DPAD_RIGHT) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'F');
    if (up   & VPOD_PAD_DPAD_RIGHT) n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'f');

    if (down & VPOD_PAD_START) n = gp_push(out, n, max_out, VPOD_PAD_ACT_QUICK_MENU, 0);
    int lt_on = lt >= 128;
    if (lt_on && !st->prev_lt) n = gp_push(out, n, max_out, VPOD_PAD_ACT_REWIND_BACK, 0);

    double mag = hypot((double)rx, (double)ry);
    if (mag > 16000.0) {
        int raw = vpod_wheel_raw96_from_xy((double)rx, -(double)ry);
        if (!st->stick_active) {
            st->stick_active = 1;
            st->stick_raw = raw;
        } else {
            int d = raw - st->stick_raw;
            if (d > 48) d -= 96;
            if (d < -48) d += 96;
            while (d >= 3 && n < max_out) {
                n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'e');
                st->stick_raw = (st->stick_raw + 3) % 96;
                d -= 3;
            }
            while (d <= -3 && n < max_out) {
                n = gp_push(out, n, max_out, VPOD_PAD_ACT_BYTE, 'q');
                st->stick_raw = (st->stick_raw + 93) % 96;
                d += 3;
            }
        }
    } else {
        st->stick_active = 0;
    }

    st->prev_buttons = buttons;
    st->prev_lt = lt_on;
    return n;
}
