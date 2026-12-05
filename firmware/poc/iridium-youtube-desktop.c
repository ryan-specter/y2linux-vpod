/*
 * iridium-youtube-desktop - lightweight X11 desktop YouTube Music client for
 * searching YouTube Music, signing in via Google TV device code, browsing
 * saved playlists, and downloading tracks directly into the iPod / Rockbox /
 * Rhythmbox library.
 *
 * Uses iridium-x11.h (zero GTK/Python dependencies) and delegates all network
 * requests and M4A/iTunesDB writes to host iridium-ctld -> iridium-youtube-ctl.
 *
 * Usage: iridium-youtube-desktop [--render-ppm FILE] [--view search|auth|playlists]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "iridium-x11.h"

#define WIN_W 456
#define WIN_H 316
#define MAX_ROWS 32

enum view_id { VIEW_SEARCH = 0, VIEW_PLAYLISTS = 1, VIEW_AUTH = 2 };

struct yt_track { char id[32], dur[16], title[128], artist[96], album[96]; };
struct yt_pl { char id[64], count[24], title[128]; };

struct act_rect { struct ix_rect r; int kind, idx; };
enum { ACT_SEARCH_BOX = 1, ACT_GO, ACT_PLAYLISTS, ACT_AUTH_BTN, ACT_SYNC, ACT_PICK_TRACK, ACT_PICK_PL, ACT_LOGOUT };

static struct {
    enum view_id view;
    char query[96];
    int query_focus;
    int signed_in;
    char who[64];
    char user_code[32], verify_url[96];

    struct yt_track tracks[MAX_ROWS];
    int n_tracks;
    struct yt_pl pls[MAX_ROWS];
    int n_pls;
    int showing_pls;
    int scroll;
    char status[160];

    struct act_rect acts[32];
    int n_acts;
} st;

static int run_ctl(char *out, size_t sz, const char *a, const char *b,
                   const char *c, const char *d, const char *e, const char *f)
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
        execlp(ctl, ctl, a, b, c, d, e, f, (char *)NULL);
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

static void refresh_auth(void)
{
    char out[512];
    st.signed_in = 0;
    st.who[0] = 0;
    if (run_ctl(out, sizeof(out), "yt", "auth-state", NULL, NULL, NULL, NULL) == 0) {
        char *f[4] = { 0 };
        if (split_tabs(out, f, 4) >= 2 && !strcmp(f[0], "signed_in") && !strcmp(f[1], "1")) {
            st.signed_in = 1;
            snprintf(st.who, sizeof(st.who), "%s",
                     (f[3] && f[3][0]) ? f[3] : (f[2] && f[2][0] ? f[2] : "Signed in"));
        }
    }
}

static void parse_tracks(char *raw)
{
    st.n_tracks = 0;
    st.showing_pls = 0;
    st.scroll = 0;
    for (char *p = raw; p && *p && st.n_tracks < MAX_ROWS; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl++ = 0;
        if (!p[0] || !strcmp(p, "ok")) { p = nl; continue; }
        char *f[6] = { 0 };
        int nf = split_tabs(p, f, 6);
        if (nf >= 3 && f[0][0] && strcmp(f[0], "error") != 0) {
            struct yt_track *t = &st.tracks[st.n_tracks++];
            snprintf(t->id, sizeof(t->id), "%s", f[0]);
            snprintf(t->dur, sizeof(t->dur), "%s", nf > 1 ? f[1] : "--:--");
            snprintf(t->title, sizeof(t->title), "%s", f[2]);
            snprintf(t->artist, sizeof(t->artist), "%s", nf > 3 ? f[3] : "");
            snprintf(t->album, sizeof(t->album), "%s", nf > 4 ? f[4] : "");
        }
        p = nl;
    }
}

static void add_act(int x, int y, int w, int h, int kind, int idx)
{
    if (st.n_acts >= 32) return;
    st.acts[st.n_acts++] = (struct act_rect){ { x, y, w, h }, kind, idx };
}

static void render_ui(struct ix_app *a)
{
    st.n_acts = 0;
    ix_fill(a, 0, 0, a->w, a->h, IX_BG);

    /* Top action bar */
    ix_box(a, 10, 8, 224, 28, IX_CARD, st.query_focus ? IX_ACCENT : IX_BORDER);
    add_act(10, 8, 224, 28, ACT_SEARCH_BOX, 0);
    ix_text(a, &UI_SMALL, 18, 26, st.query[0] ? st.query : "Search YouTube Music...",
            st.query[0] ? IX_TEXT : IX_DIM, 208);

    struct ix_rect bgo = { 238, 8, 52, 28 }, bpl = { 294, 8, 72, 28 }, bau = { 370, 8, 76, 28 };
    ix_btn(a, bgo, "Find", 1, 0); add_act(bgo.x, bgo.y, bgo.w, bgo.h, ACT_GO, 0);
    ix_btn(a, bpl, "Playlists", 0, st.view == VIEW_PLAYLISTS); add_act(bpl.x, bpl.y, bpl.w, bpl.h, ACT_PLAYLISTS, 0);
    ix_btn(a, bau, st.signed_in ? "Account" : "Sign in", 0, st.view == VIEW_AUTH);
    add_act(bau.x, bau.y, bau.w, bau.h, ACT_AUTH_BTN, 0);

    int cy = 44;
    if (st.view == VIEW_AUTH) {
        ix_box(a, 10, cy, a->w - 20, 238, IX_CARD, IX_BORDER);
        if (st.signed_in) {
            char msg[96];
            snprintf(msg, sizeof(msg), "Signed in as %s", st.who);
            ix_text(a, &UI_ROW, 24, cy + 44, msg, IX_TEXT, a->w - 48);
            struct ix_rect blo = { 24, cy + 74, 120, 32 };
            ix_btn(a, blo, "Sign out", 0, 0); add_act(blo.x, blo.y, blo.w, blo.h, ACT_LOGOUT, 0);
        } else {
            ix_text(a, &UI_ROW, 24, cy + 36, "Google Device Sign-In", IX_TEXT, a->w - 48);
            char uline[128];
            snprintf(uline, sizeof(uline), "Open in browser: %s", st.verify_url[0] ? st.verify_url : "https://www.google.com/device");
            ix_text(a, &UI_SMALL, 24, cy + 68, uline, IX_DIM, a->w - 48);
            ix_box(a, 24, cy + 86, 220, 48, IX_BG, IX_ACCENT);
            ix_text(a, &UI_TITLE, 44, cy + 118, st.user_code[0] ? st.user_code : "Starting...", IX_ACCENT, 190);
            ix_text(a, &UI_SMALL, 24, cy + 162, "Waiting automatically after clicking Sign in.", IX_DIM, a->w - 48);
        }
    } else if (st.view == VIEW_PLAYLISTS && st.showing_pls) {
        ix_box(a, 10, cy, a->w - 20, 238, IX_CARD, IX_BORDER);
        for (int i = 0; i < 6; i++) {
            int idx = st.scroll + i;
            if (idx >= st.n_pls) break;
            int ry = cy + 6 + i * 38;
            ix_text(a, &UI_SMALL, 20, ry + 22, st.pls[idx].title, IX_TEXT, 310);
            struct ix_rect bop = { 354, ry + 5, 80, 26 };
            ix_btn(a, bop, "Open", 0, 0);
            add_act(bop.x, bop.y, bop.w, bop.h, ACT_PICK_PL, idx);
        }
        if (st.n_pls == 0)
            ix_text(a, &UI_SMALL, 24, cy + 40, "No playlists loaded (Sign in required).", IX_DIM, a->w - 48);
    } else {
        ix_box(a, 10, cy, a->w - 20, 238, IX_CARD, IX_BORDER);
        for (int i = 0; i < 6; i++) {
            int idx = st.scroll + i;
            if (idx >= st.n_tracks) break;
            int ry = cy + 6 + i * 38;
            char line[192];
            snprintf(line, sizeof(line), "%s%s%s", st.tracks[idx].title,
                     st.tracks[idx].artist[0] ? " - " : "", st.tracks[idx].artist);
            ix_text(a, &UI_SMALL, 20, ry + 22, line, IX_TEXT, 290);
            ix_text(a, &UI_SMALL, 318, ry + 22, st.tracks[idx].dur, IX_DIM, 42);
            struct ix_rect bdl = { 366, ry + 5, 70, 26 };
            ix_btn(a, bdl, "Get", 1, 0);
            add_act(bdl.x, bdl.y, bdl.w, bdl.h, ACT_PICK_TRACK, idx);
        }
        if (st.n_tracks == 0)
            ix_text(a, &UI_SMALL, 24, cy + 40, "Type a song or artist above and press Find (or Enter).", IX_DIM, a->w - 48);
    }

    ix_fill(a, 0, a->h - 26, a->w, 26, IX_BTN);
    ix_text(a, &UI_SMALL, 10, a->h - 8, st.status[0] ? st.status : "Ready", IX_DIM, a->w - 110);
    struct ix_rect bsy = { a->w - 96, a->h - 23, 88, 20 };
    ix_btn(a, bsy, "Sync Lib", 0, 0); add_act(bsy.x, bsy.y, bsy.w, bsy.h, ACT_SYNC, 0);
    ix_present(a);
}

static void do_search(struct ix_app *a)
{
    if (!st.query[0]) return;
    st.view = VIEW_SEARCH;
    snprintf(st.status, sizeof(st.status), "Searching '%s'...", st.query);
    render_ui(a);
    char *out = malloc(32768);
    if (!out) return;
    if (run_ctl(out, 32768, "yt", "search", st.query, NULL, NULL, NULL) == 0) {
        parse_tracks(out);
        snprintf(st.status, sizeof(st.status), "Found %d track(s) - click Get to download", st.n_tracks);
    } else {
        snprintf(st.status, sizeof(st.status), "Search failed (check Wi-Fi)");
    }
    free(out);
    render_ui(a);
}

static void handle_click(struct ix_app *a, int x, int y)
{
    char out[32768];
    for (int i = 0; i < st.n_acts; i++) {
        if (!ix_hit(st.acts[i].r, x, y)) continue;
        int k = st.acts[i].kind, idx = st.acts[i].idx;
        if (k == ACT_SEARCH_BOX) {
            st.query_focus = 1;
            render_ui(a);
        } else if (k == ACT_GO) {
            do_search(a);
        } else if (k == ACT_SYNC) {
            snprintf(st.status, sizeof(st.status), "Syncing music library...");
            render_ui(a);
            int rc = run_ctl(out, sizeof(out), "library-sync", NULL, NULL, NULL, NULL, NULL);
            snprintf(st.status, sizeof(st.status), rc == 0 ? "Library synced cleanly" : "Library sync failed");
            render_ui(a);
        } else if (k == ACT_AUTH_BTN) {
            st.view = VIEW_AUTH;
            refresh_auth();
            if (!st.signed_in && run_ctl(out, sizeof(out), "yt", "auth-begin", NULL, NULL, NULL, NULL) == 0) {
                char *f[5] = { 0 };
                if (split_tabs(out, f, 5) >= 3 && !strcmp(f[0], "code")) {
                    snprintf(st.user_code, sizeof(st.user_code), "%s", f[1]);
                    snprintf(st.verify_url, sizeof(st.verify_url), "%s", f[2]);
                    snprintf(st.status, sizeof(st.status), "Enter %s at %s", st.user_code, st.verify_url);
                }
            }
            render_ui(a);
        } else if (k == ACT_LOGOUT) {
            run_ctl(out, sizeof(out), "yt", "auth-logout", NULL, NULL, NULL, NULL);
            refresh_auth();
            snprintf(st.status, sizeof(st.status), "Signed out");
            render_ui(a);
        } else if (k == ACT_PLAYLISTS) {
            st.view = VIEW_PLAYLISTS;
            st.showing_pls = 1;
            st.n_pls = 0;
            st.scroll = 0;
            snprintf(st.status, sizeof(st.status), "Loading playlists...");
            render_ui(a);
            if (run_ctl(out, sizeof(out), "yt", "playlists", NULL, NULL, NULL, NULL) == 0) {
                for (char *p = out; p && *p && st.n_pls < MAX_ROWS; ) {
                    char *nl = strchr(p, '\n');
                    if (nl) *nl++ = 0;
                    if (!p[0] || !strcmp(p, "ok")) { p = nl; continue; }
                    char *f[3] = { 0 };
                    if (split_tabs(p, f, 3) >= 3 && strcmp(f[0], "error") != 0) {
                        snprintf(st.pls[st.n_pls].id, 64, "%s", f[0]);
                        snprintf(st.pls[st.n_pls].count, 24, "%s", f[1]);
                        snprintf(st.pls[st.n_pls].title, 128, "%s", f[2]);
                        st.n_pls++;
                    }
                    p = nl;
                }
                snprintf(st.status, sizeof(st.status), "Loaded %d playlist(s)", st.n_pls);
            } else {
                snprintf(st.status, sizeof(st.status), "Sign in first to browse playlists");
            }
            render_ui(a);
        } else if (k == ACT_PICK_PL) {
            snprintf(st.status, sizeof(st.status), "Loading %s...", st.pls[idx].title);
            render_ui(a);
            if (run_ctl(out, sizeof(out), "yt", "playlist", st.pls[idx].id, NULL, NULL, NULL) == 0) {
                parse_tracks(out);
                snprintf(st.status, sizeof(st.status), "%s: %d track(s)", st.pls[idx].title, st.n_tracks);
            }
            render_ui(a);
        } else if (k == ACT_PICK_TRACK) {
            struct yt_track *t = &st.tracks[idx];
            snprintf(st.status, sizeof(st.status), "Downloading %s...", t->title);
            render_ui(a);
            int rc = run_ctl(out, sizeof(out), "yt", "download", t->id, t->title, t->artist, t->album);
            snprintf(st.status, sizeof(st.status), rc == 0
                     ? "Saved to iPod / Rockbox / Rhythmbox library!"
                     : "Download failed");
            render_ui(a);
        }
        return;
    }
}

int main(int argc, char **argv)
{
    const char *render_ppm = NULL;
    memset(&st, 0, sizeof(st));
    st.query_focus = 1;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--render-ppm") && i + 1 < argc) render_ppm = argv[++i];
        else if (!strcmp(argv[i], "--view") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "auth")) st.view = VIEW_AUTH;
            else if (!strcmp(v, "playlists")) { st.view = VIEW_PLAYLISTS; st.showing_pls = 1; }
        }
    }

    refresh_auth();

    struct ix_app app;
    if (render_ppm) {
        if (ix_open_headless(&app, WIN_W, WIN_H) != 0) return 1;
        render_ui(&app);
        int rc = ix_save_ppm(&app, render_ppm);
        ix_close(&app);
        return rc == 0 ? 0 : 1;
    }

    if (ix_open(&app, "YouTube Music", "iridium-youtube-desktop", WIN_W, WIN_H) != 0) {
        fprintf(stderr, "iridium-youtube-desktop: cannot connect to X display\n");
        return 1;
    }
    render_ui(&app);

    for (;;) {
        struct ix_event ev;
        int r = ix_poll_event(&app, (st.view == VIEW_AUTH && !st.signed_in && st.user_code[0]) ? 5000 : 10000, &ev);
        if (r < 0) break;
        if (r == 0) {
            if (st.view == VIEW_AUTH && !st.signed_in && st.user_code[0]) {
                char pout[512];
                if (run_ctl(pout, sizeof(pout), "yt", "auth-poll", NULL, NULL, NULL, NULL) == 0 &&
                    !strncmp(pout, "ok\t", 3)) {
                    refresh_auth();
                    snprintf(st.status, sizeof(st.status), "Signed in as %s", st.who);
                    render_ui(&app);
                }
            }
            continue;
        }
        if (ev.type == IX_EV_CLOSE) break;
        if (ev.type == IX_EV_EXPOSE) render_ui(&app);
        else if (ev.type == IX_EV_WHEEL_UP && st.scroll > 0) { st.scroll--; render_ui(&app); }
        else if (ev.type == IX_EV_WHEEL_DOWN) { st.scroll++; render_ui(&app); }
        else if (ev.type == IX_EV_CLICK) handle_click(&app, ev.x, ev.y);
        else if (ev.type == IX_EV_KEY && st.query_focus) {
            size_t ql = strlen(st.query);
            if (ev.key == IXK_ENTER) do_search(&app);
            else if (ev.key == IXK_BACKSPACE && ql > 0) { st.query[--ql] = 0; render_ui(&app); }
            else if (ev.key == IXK_CHAR && ql + 1 < sizeof(st.query)) {
                st.query[ql++] = ev.ch; st.query[ql] = 0; render_ui(&app);
            }
        }
    }
    ix_close(&app);
    return 0;
}
