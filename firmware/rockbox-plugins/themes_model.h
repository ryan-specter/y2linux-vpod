/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Rockbox theme catalogue, preview and install model for the native Rockbox
 * 4.0 (ipod6g) "Get Themes" add-on.
 *
 * Hypercall 0x101 operations 42..45 (firmware/runner/s5l8702.c) run
 * /usr/bin/iridium-themes on the Linux side:
 *   42 list      OFFSET             lines: ID NAME AUTHOR SIZE INSTALLED, ok TOTAL
 *   43 info      ID                 lines: key<TAB>value, ok
 *   44 preview   ID (job)           320x240 1-bit picture (9600 bytes)
 *   45 get       ID (job)           IRTHEME1 container of the unpacked theme
 *
 * No libc, no heap, no division: all state lives in caller .bss storage. */

#ifndef THEMES_MODEL_H
#define THEMES_MODEL_H

#include <stdint.h>

#include "rb_radio.h"

#define THEME_PAGE          50u
#define THEME_ID_LEN        16u
#define THEME_NAME_LEN      64u
#define THEME_AUTHOR_LEN    48u
#define THEME_LIC_LEN       48u
#define THEME_VERSION_LEN   32u
#define THEME_DESC_LEN      320u
#define THEME_NOTICE_LEN    96u
#define THEME_FILE_NAME_LEN 80u
#define THEME_REL_LEN       96u

/* The preview is 320x240 pixels, one bit each, MSB first, 40 bytes a row. */
#define THEME_PREVIEW_W     320
#define THEME_PREVIEW_H     240
#define THEME_PREVIEW_BYTES (THEME_PREVIEW_W * THEME_PREVIEW_H / 8)

struct theme_item {
    char id[THEME_ID_LEN];
    char name[THEME_NAME_LEN];
    char author[THEME_AUTHOR_LEN];
    uint32_t bytes;
    int installed;
};

struct theme_model {
    uint32_t offset;
    uint32_t count;
    uint32_t total;
    char notice[THEME_NOTICE_LEN];
    struct theme_item items[THEME_PAGE];
};

struct theme_info {
    char name[THEME_NAME_LEN];
    char author[THEME_AUTHOR_LEN];
    char licence[THEME_LIC_LEN];
    char version[THEME_VERSION_LEN];
    char description[THEME_DESC_LEN];
    uint32_t bytes;
    char size_text[16];
    int installed;
};

/* A file a host job made, read with rb_radio_job_read(). The caller ends the
 * job with rb_radio_job_stop() when it has finished with the file. */
struct theme_file {
    struct rb_radio_job job;
    char name[THEME_FILE_NAME_LEN];
    uint32_t bytes;
};

struct theme_install_result {
    uint32_t installed;
    uint32_t same;
    uint32_t kept;
    uint32_t failed;
    uint32_t files;
    int have_cfg;
    char cfg_rel[THEME_REL_LEN];
    uint32_t cfg_off;
    uint32_t cfg_size;
};

void theme_model_init(struct theme_model *m);

/* Ask the host for a page of up to 50 themes at `offset`. Fills
 * m->items[0..m->count-1] and m->total. Returns 1 on a valid answer. */
int theme_list(struct theme_model *m, uint32_t offset);

/* Ask for one theme's details (op 43). Returns 1 on a valid answer. */
int theme_info(struct theme_model *m, const char *id, struct theme_info *out);

/* Fetch the preview picture (op 44, as a job). Calls progress until the job
 * ends; 0 from progress stops it. Returns 1 with f->name/f->bytes filled. */
int theme_preview(struct theme_model *m, const char *id, struct theme_file *f,
                  int (*progress)(const struct rb_radio_job *job, void *ctx),
                  void *ctx);

/* Fetch the unpacked theme as one container file (op 45, as a job). */
int theme_get(struct theme_model *m, const char *id, struct theme_file *f,
              int (*progress)(const struct rb_radio_job *job, void *ctx),
              void *ctx);

/* Read the preview picture from a finished theme_preview() job into `out`
 * (THEME_PREVIEW_BYTES bytes). Does not stop the job. Returns 1 on success. */
int theme_read_preview(const struct theme_file *f, uint8_t *out);

/* Install the container from a finished theme_get() job under /.rockbox.
 * A file that already exists is left alone: counted in `same` when every byte
 * is identical, else in `kept` and never replaced. Writes the installed marker
 * themes/.iridium-theme-<id>. Does not stop the job. Returns 1 when no file
 * failed and the container was valid. */
int theme_install(struct theme_model *m, const char *id, const struct theme_file *f,
                  struct theme_install_result *res);

/* Copy the theme's first themes/<name>.cfg to /.rockbox/config.cfg, keeping the
 * previous config as config.cfg.before-iridium-theme. Returns 1 on success. */
int theme_use_config(const struct theme_file *f, const struct theme_install_result *res);

#endif /* THEMES_MODEL_H */
