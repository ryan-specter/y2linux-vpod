/* vPod and vPod Play for Y2Linux / Y2Reborn (app SDK interface 2, manifest schema 1).
 * One codebase, two manifests: vPod (full iPod Classic) and vPod Play (games only, --play).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VPOD_APP_H
#define VPOD_APP_H

#include "y2program.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VPOD_GUEST_W 320
#define VPOD_GUEST_H 240
#define VPOD_SURFACE_W 480
#define VPOD_SURFACE_H 360

#define VPOD_MAX_GAMES 64
#define VPOD_MAX_CATALOG 320

#define VPOD_EVENT_GAME_LIFE 7u /* IPE1: 1 a game mapped its window, 0 it dropped */

typedef struct {
    char id[64];      /* folder under Reprise/Games or Reprise/Apps */
    char name[128];
    char guid[64];
    char version[32];
    char author[96];
    char icon[512];   /* full path to iTunesArtwork or a PNG icon, or "" */
    char source[24];  /* "RepriseOS" or "Click-wheel" */
    char description[192];
    int64_t bytes;
    uint32_t *icon_px; /* decoded and fitted icon (ARGB), owned by the game list */
    int icon_w, icon_h;
} vpod_game;

typedef struct {
    char kind[16];    /* "game", "reprise" or "clickwheel" */
    char id[64];
    char name[128];
    char version[32];
    char author[96];
    char description[256];
    char url[384];    /* raw URL */
    char media_url[384]; /* media URL (LFS) tried first */
    char sha256[65];
    int64_t bytes;
    bool installed;
} vpod_catalog_item;

typedef struct {
    bool play;
    char app_dir[512];     /* cwd: the app folder */
    char data_dir[512];    /* Y2_PROGRAM_DATA (also HOME) */
    char drive_dir[512];   /* folder-backed VDISK */
    char state_dir[512];   /* data_dir/tmp: runner tmp, fifo, logs */
    char runner_path[512];
    char body_path[512];
    char catalog_path[512];
    char play_rvx_path[512];
} vpod_env;

/* util.c: files, XML plists, SHA-256, external tools */
char *vpod_read_file(const char *path, size_t *size_out);
bool vpod_write_file(const char *path, const void *data, size_t size);
bool vpod_mkdirs(const char *path);
bool vpod_copy_file(const char *from, const char *to);
void vpod_rm_rf(const char *path);
bool plist_get_string(const char *xml, const char *key, char *out, size_t size);
bool plist_get_bool(const char *xml, const char *key, bool *out);
char *plist_clean_clickwheel_manifest(const char *xml, size_t *out_size);
bool vpod_sha256_file(const char *path, char hex[65]);
int vpod_spawn_tool(char *const argv[]);
int vpod_wait_tool(int pid, int *status);

/* runner.c: the vPod Classic engine child process, frame stream, audio */
typedef void (*vpod_frame_fn)(void *user, const uint8_t *rgb565, int w, int h, uint32_t seq);
typedef void (*vpod_event_fn)(void *user, uint16_t kind, uint32_t value);
typedef struct vpod_runner vpod_runner;

vpod_runner *runner_start(const vpod_env *env, vpod_frame_fn on_frame, vpod_event_fn on_event, void *user);
bool runner_alive(vpod_runner *r);
int runner_exit_status(vpod_runner *r);
void runner_poll(vpod_runner *r);
int runner_audio_read(vpod_runner *r, int16_t *samples, int max_samples);
bool runner_send(vpod_runner *r, const char *bytes, size_t n);
void runner_stop(vpod_runner *r);
void runner_free(vpod_runner *r);
uint32_t vpod_rgb565_to_rgb32(uint16_t px);

/* catalog.c: installed games, shared catalog, install */
int games_scan(const char *drive_dir, vpod_game *out, int max);
void games_free(vpod_game *games, int count);
int catalog_load(const char *path, vpod_catalog_item *out, int max);
void catalog_mark_installed(vpod_catalog_item *items, int count, const vpod_game *games, int game_count);
void games_enrich(vpod_game *games, int count, const vpod_catalog_item *items, int item_count);
typedef struct {
    void (*tick)(void *user, const char *phase);
    bool (*cancelled)(void *user);
    void *user;
} vpod_install_hooks;
bool catalog_install(const vpod_env *env, const vpod_catalog_item *item,
                     const vpod_install_hooks *hooks, char *err, size_t errsz);
bool play_stage_request(const vpod_env *env, const char *request, char *err, size_t errsz);

/* picker.c: drawing on the 480x360 surface */
typedef struct {
    const vpod_game *games;
    int count;
    int selected;
    int page;
    const char *status;
    bool busy;
} vpod_picker_view;

typedef struct {
    const vpod_catalog_item *items;
    int count;
    int selected;
    int top;
    const char *status;
    bool busy;
} vpod_catalog_view;

void draw_full_guest(y2_program *p, const uint32_t *pixels, bool has_frame, const char *status);
void draw_play_guest(y2_program *p, const uint32_t *pixels, bool has_frame, bool in_game, const char *status);
void draw_play_picker(y2_program *p, const vpod_picker_view *v);
void draw_play_catalog(y2_program *p, const vpod_catalog_view *v);
void draw_message(y2_program *p, const char *title, const char *text);

#endif
