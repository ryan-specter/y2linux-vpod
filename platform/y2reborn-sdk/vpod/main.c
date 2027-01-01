/* vPod and vPod Play for Y2Linux / Y2Reborn.
 *
 * vPod (full): boots RepriseOS on the vPod Classic engine and shows the
 * 320x240 guest panel 1:1 centred on the 480x360 app surface, with the wheel
 * and buttons mapped to the shared key bytes.
 *
 * vPod Play (--play): the same engine, feature-flagged. The app boots RepriseOS
 * on its Games screen and locks the user there; quitting a game stops the
 * guest and returns to the native game picker (icons + manifest details + Add
 * more over the shared RepriseOS + click-wheel catalog). Choosing a game boots
 * straight into it through the request-file-gated Play Launcher extension.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "vpod.h"
#include "y2ui.h"
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef enum { VIEW_FULL_GUEST, VIEW_PICKER, VIEW_CATALOG, VIEW_PLAY_GUEST, VIEW_MESSAGE } view_kind;
typedef enum { MSG_INFO, MSG_RESTART_FULL } message_action;

typedef struct {
    vpod_env env;
    y2_program *p;
    view_kind view;
    vpod_game games[VPOD_MAX_GAMES];
    int game_count;
    vpod_catalog_item catalog[VPOD_MAX_CATALOG];
    int catalog_count;
    int picker_sel, picker_page;
    int cat_sel, cat_top;
    char status[200];
    char message_title[64], message_text[512];
    message_action message_action;
    vpod_runner *runner;
    bool guest_in_game;
    char guest_game_id[64];
    bool guest_games_screen;
    uint32_t *guest_pixels;
    int guest_w, guest_h;
    bool guest_frame_has;
    bool frame_dirty;
    bool redraw;
    bool ended;
    bool return_to_picker;
    /* audio */
    y2_sound *sound;
    int sound_rate;
    bool sound_failed;
    int volume_cb;
    int16_t *audio_ring;
    int audio_frames, audio_cap;
} app_state;

static app_state g;

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool dir_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ---- Guest frames and events ---- */

static void on_frame(void *user, const uint8_t *rgb565, int w, int h, uint32_t seq) {
    (void)user; (void)seq;
    if (w != VPOD_GUEST_W || h != VPOD_GUEST_H) return;
    if (!g.guest_pixels) g.guest_pixels = malloc((size_t)w * (size_t)h * 4u);
    if (!g.guest_pixels) return;
    size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) {
        uint16_t px = (uint16_t)(rgb565[i * 2] | (rgb565[i * 2 + 1] << 8));
        g.guest_pixels[i] = vpod_rgb565_to_rgb32(px);
    }
    g.guest_w = w;
    g.guest_h = h;
    g.guest_frame_has = true;
    g.frame_dirty = true;
}

static void close_sound(void) {
    if (g.sound) { y2_sound_close(g.sound); g.sound = NULL; }
}

static void ensure_sound(void) {
    if (g.sound || g.sound_failed) return;
    g.sound = y2_sound_open(g.p, g.sound_rate, 2);
    if (!g.sound) g.sound_failed = true;
}

static void on_event(void *user, uint16_t kind, uint32_t value) {
    (void)user;
    if (kind == VPOD_EVENT_GAME_LIFE) {
        if (value == 1) {
            g.guest_in_game = true;
            g.status[0] = 0;
            g.redraw = true;
        } else if (value == 0) {
            if (g.env.play && g.view == VIEW_PLAY_GUEST) {
                g.guest_in_game = false;
                g.return_to_picker = true;
            }
        }
        return;
    }
    if (kind == 5) { /* FRAMEOUT_EVENT_AUDIO_RATE */
        if (value >= 8000 && value <= 96000 && (int)value != g.sound_rate) {
            g.sound_rate = (int)value;
            if (g.sound) { close_sound(); ensure_sound(); }
        }
        return;
    }
    if (kind == 2) { /* FRAMEOUT_EVENT_VOLUME: attenuation in cB, 0xffff mute */
        g.volume_cb = (value & 0xffffu) == 0xffffu ? 0x7fff : (int)(value & 0xffffu);
        return;
    }
}

/* ---- Audio pump ---- */

static void pump_audio(void) {
    if (!g.runner) return;
    if (!g.audio_ring) {
        g.audio_cap = 16384; /* stereo frames */
        g.audio_ring = malloc((size_t)g.audio_cap * 2u * sizeof(int16_t));
        if (!g.audio_ring) return;
    }
    /* Pull PCM from the runner's stdout (non-blocking). */
    for (;;) {
        if (g.audio_frames >= g.audio_cap) break;
        int room = g.audio_cap - g.audio_frames;
        int got = runner_audio_read(g.runner, g.audio_ring + (size_t)g.audio_frames * 2u, room);
        if (got <= 0) break;
        g.audio_frames += got;
    }
    if (g.audio_frames > 0) {
        ensure_sound();
        if (g.sound) {
            double gain = g.volume_cb == 0x7fff ? 0.0 : pow(10.0, -(double)g.volume_cb / 200.0);
            if (gain < 0.999) {
                for (int i = 0; i < g.audio_frames * 2; i++)
                    g.audio_ring[i] = (int16_t)((double)g.audio_ring[i] * gain);
            }
            int took = y2_sound_write(g.sound, g.audio_ring, g.audio_frames);
            if (took < 0) {
                y2_sound_close(g.sound);
                g.sound = NULL;
                g.sound_failed = true;
                g.audio_frames = 0;
            } else if (took > 0) {
                if (took < g.audio_frames)
                    memmove(g.audio_ring, g.audio_ring + (size_t)took * 2u,
                            (size_t)(g.audio_frames - took) * 2u * sizeof(int16_t));
                g.audio_frames -= took;
            }
        } else if (g.sound_failed) {
            g.audio_frames = 0; /* no output available: drop rather than pile up */
        }
    }
}

/* ---- Games and catalog state ---- */

static void refresh_games(void) {
    games_free(g.games, g.game_count);
    g.game_count = games_scan(g.env.drive_dir, g.games, VPOD_MAX_GAMES);
    games_enrich(g.games, g.game_count, g.catalog, g.catalog_count);
    int tiles = g.game_count + 1;
    if (g.picker_sel >= tiles) g.picker_sel = tiles - 1;
    if (g.picker_sel < 0) g.picker_sel = 0;
    g.picker_page = g.picker_sel / 6;
}

static void mark_catalog_installed(void) {
    catalog_mark_installed(g.catalog, g.catalog_count, g.games, g.game_count);
}

/* ---- Guest lifecycle ---- */

static void stop_guest(void) {
    if (g.runner) {
        runner_stop(g.runner);
        runner_free(g.runner);
        g.runner = NULL;
    }
    close_sound();
    g.sound_failed = false;
    g.sound_rate = 44100;
    g.audio_frames = 0;
    g.guest_frame_has = false;
    g.guest_in_game = false;
    g.guest_games_screen = false;
    g.guest_game_id[0] = 0;
    g.volume_cb = 0;
    g.frame_dirty = true;
}

static bool start_guest(void) {
    stop_guest();
    if (!file_exists(g.env.runner_path)) {
        snprintf(g.status, sizeof g.status, "vPod engine missing (vpod-runner)");
        return false;
    }
    if (!file_exists(g.env.body_path)) {
        snprintf(g.status, sizeof g.status, "Guest firmware missing (assets/reprise.bin)");
        return false;
    }
    g.runner = runner_start(&g.env, on_frame, on_event, NULL);
    if (!g.runner) {
        snprintf(g.status, sizeof g.status, "Cannot start the vPod engine");
        return false;
    }
    return true;
}

static void show_message(const char *title, const char *text, message_action action) {
    snprintf(g.message_title, sizeof g.message_title, "%s", title);
    snprintf(g.message_text, sizeof g.message_text, "%s", text);
    g.message_action = action;
    g.view = VIEW_MESSAGE;
    g.redraw = true;
}

static void play_back_to_picker(const char *status) {
    stop_guest();
    refresh_games();
    mark_catalog_installed();
    if (status) snprintf(g.status, sizeof g.status, "%s", status);
    else g.status[0] = 0;
    g.view = VIEW_PICKER;
    g.redraw = true;
}

static void play_launch_game(int idx) {
    if (idx < 0 || idx >= g.game_count) return;
    const char *id = g.games[idx].id;
    char err[160] = "";
    if (!play_stage_request(&g.env, id, err, sizeof err)) {
        snprintf(g.status, sizeof g.status, "%s", err);
        g.redraw = true;
        return;
    }
    snprintf(g.guest_game_id, sizeof g.guest_game_id, "%s", id);
    g.guest_games_screen = false;
    g.guest_in_game = false;
    snprintf(g.status, sizeof g.status, "Starting %s…", g.games[idx].name);
    if (!start_guest()) { g.view = VIEW_PICKER; g.redraw = true; return; }
    g.view = VIEW_PLAY_GUEST;
    g.redraw = true;
}

static void play_open_games_screen(void) {
    char err[160] = "";
    if (!play_stage_request(&g.env, "@games", err, sizeof err)) {
        snprintf(g.status, sizeof g.status, "%s", err);
        g.view = VIEW_PICKER;
        g.redraw = true;
        return;
    }
    g.guest_game_id[0] = 0;
    g.guest_games_screen = true;
    g.guest_in_game = false;
    g.status[0] = 0;
    if (!start_guest()) { g.view = VIEW_PICKER; g.redraw = true; return; }
    g.view = VIEW_PLAY_GUEST;
    g.redraw = true;
}

static void full_start(void) {
    if (!start_guest()) {
        show_message("vPod could not start", g.status, MSG_RESTART_FULL);
        return;
    }
    g.status[0] = 0;
    g.view = VIEW_FULL_GUEST;
    g.redraw = true;
}

/* ---- Catalog install with progress ---- */

typedef struct {
    y2_program *p;
    app_state *st;
    int item;
} install_ui;

static void install_tick(void *user, const char *phase) {
    install_ui *ui = user;
    app_state *st = ui->st;
    const vpod_catalog_item *it = &st->catalog[ui->item];
    vpod_catalog_view view = {
        .items = st->catalog, .count = st->catalog_count, .selected = st->cat_sel, .top = st->cat_top,
    };
    char line[200];
    snprintf(line, sizeof line, "%s %s…", phase, it->name);
    view.status = line;
    draw_play_catalog(ui->p, &view);
    y2_present(ui->p);
    y2_event e = y2_wait(ui->p, 30);
    for (; e.kind != Y2_NOTHING && !st->ended; e = y2_wait(ui->p, 0))
        if (e.kind == Y2_END) st->ended = true;
}

static bool install_cancelled(void *user) {
    install_ui *ui = user;
    return ui->st->ended;
}

static void play_install(int idx) {
    if (idx < 0 || idx >= g.catalog_count) return;
    const vpod_catalog_item *it = &g.catalog[idx];
    char err[200] = "";
    install_ui ui = {.p = g.p, .st = &g, .item = idx};
    vpod_install_hooks hooks = {.tick = install_tick, .cancelled = install_cancelled, .user = &ui};
    bool ok = catalog_install(&g.env, it, &hooks, err, sizeof err);
    if (ok) {
        refresh_games();
        mark_catalog_installed();
        snprintf(g.status, sizeof g.status, "Installed %s", it->name);
    } else if (!g.ended) {
        snprintf(g.status, sizeof g.status, "%s", err[0] ? err : "Install failed");
    }
    g.redraw = true;
}

/* ---- Input ---- */

static char key_for_event(y2_event e) {
    if (e.kind == Y2_PRESSED) {
        switch (e.button) {
        case Y2_WHEEL_ON: return 'e';
        case Y2_WHEEL_BACK: return 'q';
        case Y2_SELECT: return '\n';
        case Y2_BACK: return 'M';
        case Y2_PREVIOUS: return 'B';
        case Y2_NEXT: return 'F';
        case Y2_PLAY: return 'P';
        case Y2_VOLUME_UP: return 'V';
        case Y2_VOLUME_DOWN: return 'N';
        default: return 0;
        }
    }
    if (e.kind == Y2_RELEASED) {
        switch (e.button) {
        case Y2_SELECT: return '0';
        case Y2_BACK: return 'm';
        case Y2_PREVIOUS: return 'b';
        case Y2_NEXT: return 'f';
        case Y2_PLAY: return 'p';
        case Y2_VOLUME_UP: return 'v';
        case Y2_VOLUME_DOWN: return 'n';
        default: return 0;
        }
    }
    return 0;
}

static void move_picker(int delta) {
    int tiles = g.game_count + 1;
    int sel = g.picker_sel + delta;
    if (sel < 0) sel = 0;
    if (sel >= tiles) sel = tiles - 1;
    if (sel != g.picker_sel) {
        g.picker_sel = sel;
        g.picker_page = sel / 6;
        g.status[0] = 0;
        g.redraw = true;
    }
}

static void move_catalog(int delta) {
    if (g.catalog_count <= 0) return;
    int sel = g.cat_sel + delta;
    if (sel < 0) sel = 0;
    if (sel >= g.catalog_count) sel = g.catalog_count - 1;
    if (sel != g.cat_sel) {
        g.cat_sel = sel;
        if (g.cat_sel < g.cat_top) g.cat_top = g.cat_sel;
        if (g.cat_sel >= g.cat_top + 8) g.cat_top = g.cat_sel - 7;
        g.redraw = true;
    }
}

static void open_catalog(void) {
    if (g.catalog_count == 0) g.catalog_count = catalog_load(g.env.catalog_path, g.catalog, VPOD_MAX_CATALOG);
    mark_catalog_installed();
    g.cat_sel = 0;
    g.cat_top = 0;
    g.status[0] = 0;
    g.view = VIEW_CATALOG;
    g.redraw = true;
}

static void handle_event(y2_event e) {
    if (e.kind == Y2_END) { g.ended = true; return; }
    if (e.kind == Y2_REDRAW) { g.redraw = true; return; }
    if (e.kind == Y2_MENU) { g.ended = true; return; }
    char key = key_for_event(e);
    if (!key) return;

    switch (g.view) {
    case VIEW_PICKER:
        if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_ON) move_picker(1);
        else if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_BACK) move_picker(-1);
        else if (e.kind == Y2_PRESSED && e.button == Y2_SELECT) {
            if (g.picker_sel == g.game_count) open_catalog();
            else play_launch_game(g.picker_sel);
        }
        break;
    case VIEW_CATALOG:
        if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_ON) move_catalog(1);
        else if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_BACK) move_catalog(-1);
        else if (e.kind == Y2_PRESSED && e.button == Y2_SELECT) {
            if (g.catalog_count > 0) play_install(g.cat_sel);
        } else if (e.kind == Y2_PRESSED && e.button == Y2_BACK) {
            refresh_games();
            g.status[0] = 0;
            g.view = VIEW_PICKER;
            g.redraw = true;
        }
        break;
    case VIEW_PLAY_GUEST:
        if (!g.guest_in_game && e.kind == Y2_PRESSED && e.button == Y2_BACK) {
            /* Locked to the Games screen: Back leaves the guest, never the menu. */
            play_back_to_picker(NULL);
            break;
        }
        if (!g.guest_in_game && e.kind == Y2_RELEASED && e.button == Y2_BACK) break;
        if (g.runner) runner_send(g.runner, &key, 1);
        break;
    case VIEW_FULL_GUEST:
        if (g.runner) runner_send(g.runner, &key, 1);
        break;
    case VIEW_MESSAGE:
        if (e.kind == Y2_PRESSED && (e.button == Y2_SELECT || e.button == Y2_BACK)) {
            if (g.message_action == MSG_RESTART_FULL) full_start();
            else if (g.env.play) play_back_to_picker(NULL);
            else full_start();
        }
        break;
    }
}

/* ---- Drawing ---- */

static void draw_current(void) {
    switch (g.view) {
    case VIEW_FULL_GUEST:
        draw_full_guest(g.p, g.guest_pixels, g.guest_frame_has, g.status);
        break;
    case VIEW_PICKER: {
        vpod_picker_view v = {
            .games = g.games, .count = g.game_count, .selected = g.picker_sel,
            .page = g.picker_page, .status = g.status,
        };
        draw_play_picker(g.p, &v);
        break;
    }
    case VIEW_CATALOG: {
        vpod_catalog_view v = {
            .items = g.catalog, .count = g.catalog_count, .selected = g.cat_sel,
            .top = g.cat_top, .status = g.status,
        };
        draw_play_catalog(g.p, &v);
        break;
    }
    case VIEW_PLAY_GUEST:
        draw_play_guest(g.p, g.guest_pixels, g.guest_frame_has, g.guest_in_game, g.status);
        break;
    case VIEW_MESSAGE:
        draw_message(g.p, g.message_title, g.message_text);
        break;
    }
}

/* ---- Paths and startup ---- */

static bool copy_default(char *dst, size_t size, const char *env_name, const char *fallback) {
    const char *v = getenv(env_name);
    if (v && *v) return snprintf(dst, size, "%s", v) < (int)size;
    return snprintf(dst, size, "%s", fallback) < (int)size;
}

static bool store_claim(const char *location, char *drive, size_t drive_size) {
    char store[600], marker[700], mtext[64] = "";
    snprintf(store, sizeof store, "%s/.vpod-store", location);
    snprintf(marker, sizeof marker, "%s/vpod-owned", store);
    struct stat st;
    if (lstat(store, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) return false;
        if (!file_exists(marker)) return false;
        size_t n = 0;
        char *text = vpod_read_file(marker, &n);
        if (!text) return false;
        snprintf(mtext, sizeof mtext, "%s", text);
        free(text);
        if (strncmp(mtext, "vpod-store 1", 12) != 0) return false;
    } else {
        if (!vpod_mkdirs(store)) return false;
        static const char mark[] = "vpod-store 1\n";
        if (!vpod_write_file(marker, mark, sizeof mark - 1)) return false;
    }
    snprintf(drive, drive_size, "%s/drive", store);
    return vpod_mkdirs(drive);
}

static void setup_env(int argc, char **argv) {
    memset(&g, 0, sizeof g);
    g.sound_rate = 44100;
    g.volume_cb = 0;
    bool play = getenv("VPOD_PLAY") && atoi(getenv("VPOD_PLAY")) != 0;
    const char *id = getenv("Y2_PROGRAM_ID");
    if (id && !strcmp(id, "vpod-play")) play = true;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--play")) play = true;
    g.env.play = play;
    if (!getcwd(g.env.app_dir, sizeof g.env.app_dir)) snprintf(g.env.app_dir, sizeof g.env.app_dir, ".");
    const char *data = getenv("VPOD_DATA_DIR");
    if (!data || !*data) data = getenv("Y2_PROGRAM_DATA");
    if (!data || !*data) data = getenv("HOME");
    if (!data || !*data) data = g.env.app_dir;
    snprintf(g.env.data_dir, sizeof g.env.data_dir, "%s", data);
    snprintf(g.env.state_dir, sizeof g.env.state_dir, "%s/tmp", g.env.data_dir);
    vpod_mkdirs(g.env.data_dir);
    vpod_mkdirs(g.env.state_dir);

    char fallback[600];
    snprintf(fallback, sizeof fallback, "%s/drive", g.env.data_dir);
    const char *drive_env = getenv("VPOD_DRIVE");
    if (drive_env && *drive_env) {
        snprintf(g.env.drive_dir, sizeof g.env.drive_dir, "%s", drive_env);
        vpod_mkdirs(g.env.drive_dir);
    } else if (play) {
        snprintf(g.env.drive_dir, sizeof g.env.drive_dir, "%s", fallback);
        vpod_mkdirs(g.env.drive_dir);
    } else {
        char drive[600];
        if (dir_exists("/media/sd") && access("/media/sd", W_OK) == 0 &&
            store_claim("/media/sd", drive, sizeof drive)) {
            snprintf(g.env.drive_dir, sizeof g.env.drive_dir, "%s", drive);
        } else {
            snprintf(g.env.drive_dir, sizeof g.env.drive_dir, "%s", fallback);
            vpod_mkdirs(g.env.drive_dir);
        }
    }
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s/assets/vpod-runner", g.env.app_dir);
    copy_default(g.env.runner_path, sizeof g.env.runner_path, "VPOD_RUNNER", tmp);
    snprintf(tmp, sizeof tmp, "%s/assets/reprise.bin", g.env.app_dir);
    copy_default(g.env.body_path, sizeof g.env.body_path, "VPOD_BODY", tmp);
    snprintf(tmp, sizeof tmp, "%s/assets/catalog.json", g.env.app_dir);
    copy_default(g.env.catalog_path, sizeof g.env.catalog_path, "VPOD_CATALOG", tmp);
    snprintf(tmp, sizeof tmp, "%s/assets/play-launcher.rvx", g.env.app_dir);
    copy_default(g.env.play_rvx_path, sizeof g.env.play_rvx_path, "VPOD_PLAY_RVX", tmp);
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    setup_env(argc, argv);
    g.p = y2_open();
    if (!g.p) return 1;

    if (g.env.play) {
        if (file_exists(g.env.catalog_path))
            g.catalog_count = catalog_load(g.env.catalog_path, g.catalog, VPOD_MAX_CATALOG);
        refresh_games();
        mark_catalog_installed();
        g.picker_sel = 0;
        const char *start = getenv("VPOD_START");
        if (start && !strcmp(start, "picker")) {
            g.view = VIEW_PICKER;
        } else if (start && !strcmp(start, "catalog")) {
            open_catalog();
        } else if (start && !strncmp(start, "game:", 5)) {
            g.view = VIEW_PICKER;
            for (int i = 0; i < g.game_count; i++)
                if (!strcmp(g.games[i].id, start + 5)) { play_launch_game(i); break; }
        } else if (file_exists(g.env.play_rvx_path) && file_exists(g.env.runner_path) &&
                   file_exists(g.env.body_path)) {
            play_open_games_screen();
        } else {
            g.view = VIEW_PICKER;
            snprintf(g.status, sizeof g.status, "Add games or install the app assets to start RepriseOS");
        }
    } else {
        g.view = VIEW_FULL_GUEST;
        full_start();
    }

    bool dirty = true;
    int64_t next_anim = 0;
    for (;;) {
        if (g.ended) break;
        y2_event e = y2_wait(g.p, g.runner ? 10 : 60);
        for (; e.kind != Y2_NOTHING && !g.ended; e = y2_wait(g.p, 0)) handle_event(e);
        if (g.ended) break;
        if (g.runner) {
            runner_poll(g.runner);
            if (g.view == VIEW_FULL_GUEST || g.view == VIEW_PLAY_GUEST) pump_audio();
        }
        if (g.return_to_picker) {
            g.return_to_picker = false;
            play_back_to_picker(NULL);
        }
        if (g.runner && !runner_alive(g.runner) &&
            (g.view == VIEW_FULL_GUEST || g.view == VIEW_PLAY_GUEST)) {
            int status = runner_exit_status(g.runner);
            bool was_full = g.view == VIEW_FULL_GUEST;
            stop_guest();
            if (was_full) {
                char why[160];
                snprintf(why, sizeof why, "The emulator ended unexpectedly (status %d).", status);
                show_message("vPod stopped", why, MSG_RESTART_FULL);
            } else {
                play_back_to_picker("RepriseOS stopped");
            }
            dirty = true;
        }
        if (g.frame_dirty || g.redraw) {
            draw_current();
            y2_present(g.p);
            g.frame_dirty = false;
            g.redraw = false;
            dirty = false;
        } else if (dirty) {
            draw_current();
            y2_present(g.p);
            dirty = false;
        }
        /* A quiet animation while the guest is booting: keep the status line alive. */
        if (g.runner && !g.guest_frame_has && (g.view == VIEW_FULL_GUEST || g.view == VIEW_PLAY_GUEST)) {
            int64_t now = y2_ms();
            if (now >= next_anim) {
                next_anim = now + 250;
                draw_current();
                y2_present(g.p);
            }
        }
    }
    stop_guest();
    close_sound();
    free(g.audio_ring);
    free(g.guest_pixels);
    games_free(g.games, g.game_count);
    y2_close(g.p);
    return 0;
}
