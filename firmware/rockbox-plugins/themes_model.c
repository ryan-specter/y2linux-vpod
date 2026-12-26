/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Rockbox theme model: op 42..45 parsing, preview bits and the IRTHEME1
 * container installer. Freestanding: no libc, no libgcc helpers. */

#include "themes_model.h"
#include "rb_api.h"
#include <stddef.h>

#define THEME_CHUNK     8192u
#define THEME_HDR_MAX   16384u
#define THEME_FILES_MAX 80u
#define THEME_CFG_MAX   8192u

static char reply[8192];

/* Container header, data chunk, comparison chunk and last preview picture.
 * All in .bss so the small plugin stack stays clear. */
static uint8_t hdr[THEME_HDR_MAX];
static uint8_t chunk[THEME_CHUNK];
static uint8_t other[THEME_CHUNK];

static struct {
    uint32_t size;
    uint32_t off;
    char rel[THEME_REL_LEN];
} entries[THEME_FILES_MAX];
static uint32_t entry_count;

static void set_notice(struct theme_model *m, const char *text)
{
    rb_str_copy(m->notice, sizeof m->notice, text ? text : "");
}

static void note_error(struct theme_model *m, int status, const char *buf)
{
    const char *msg;

    if (rb_radio_error_detail(buf, m->notice, sizeof m->notice))
        return;
    msg = rb_radio_status_text(status);
    set_notice(m, msg ? msg : "Themes failed");
}

/* Decimal digits to a number; stops at the first non-digit. */
static uint32_t parse_u32(const char *s)
{
    uint32_t v = 0;

    while (s && *s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

static const char *next_line(const char **cursor)
{
    const char *p = *cursor;

    while (p && *p) {
        const char *line;

        while (*p == '\n' || *p == '\r')
            p++;
        if (!*p)
            break;
        line = p;
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
        *cursor = p;
        return line;
    }
    *cursor = p;
    return NULL;
}

void theme_model_init(struct theme_model *m)
{
    if (!m)
        return;
    rb_mem_zero(m, (uint32_t)sizeof *m);
}

int theme_list(struct theme_model *m, uint32_t offset)
{
    char offbuf[16];
    const char *cursor, *ln;
    int res;

    if (!m)
        return 0;
    m->offset = offset;
    m->count = 0;
    m->total = 0;
    offbuf[0] = 0;
    if (offset) {
        uint32_t v = offset;
        char tmp[12];
        uint32_t n = 0;

        while (v) {
            tmp[n++] = (char)('0' + (v - (v / 10u) * 10u));
            v /= 10u;
        }
        for (uint32_t i = 0; i < n; i++)
            offbuf[i] = tmp[n - 1u - i];
        offbuf[n] = 0;
    }
    res = rb_radio_call(RB_OP_THEMES_LIST, offset ? offbuf : NULL,
                        reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;

    cursor = reply;
    while ((ln = next_line(&cursor)) != NULL) {
        char f0[8];
        char val[THEME_NAME_LEN];

        if (!rb_radio_field(ln, 0, f0, sizeof f0) || !f0[0])
            continue;
        if (rb_str_eq(f0, "ok")) {
            if (rb_radio_field(ln, 1, val, sizeof val) && val[0])
                m->total = parse_u32(val);
            continue;
        }
        if (rb_str_eq(f0, "error")) {
            if (!rb_radio_field(ln, 1, m->notice, sizeof m->notice) || !m->notice[0])
                set_notice(m, "Themes failed");
            return 0;
        }
        if (m->count >= THEME_PAGE)
            continue;
        struct theme_item *it = &m->items[m->count];
        rb_mem_zero(it, (uint32_t)sizeof *it);
        rb_str_copy(it->id, sizeof it->id, f0);
        if (!rb_radio_field(ln, 1, it->name, sizeof it->name) || !it->name[0])
            continue;
        rb_radio_field(ln, 2, it->author, sizeof it->author);
        if (rb_radio_field(ln, 3, val, sizeof val))
            it->bytes = parse_u32(val);
        if (rb_radio_field(ln, 4, val, sizeof val))
            it->installed = rb_str_eq(val, "1");
        m->count++;
    }
    if (!m->total)
        m->total = m->offset + m->count;
    set_notice(m, "");
    return 1;
}

int theme_info(struct theme_model *m, const char *id, struct theme_info *out)
{
    const char *cursor, *ln;
    int res;

    if (!m || !out || !id || !id[0])
        return 0;
    rb_mem_zero(out, (uint32_t)sizeof *out);
    res = rb_radio_call(RB_OP_THEMES_INFO, id, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;

    cursor = reply;
    while ((ln = next_line(&cursor)) != NULL) {
        char key[24];

        if (!rb_radio_field(ln, 0, key, sizeof key) || !key[0])
            continue;
        if (rb_str_eq(key, "ok"))
            break;
        if (rb_str_eq(key, "error")) {
            if (!rb_radio_field(ln, 1, m->notice, sizeof m->notice) || !m->notice[0])
                set_notice(m, "Themes failed");
            return 0;
        }
        if (rb_str_eq(key, "name"))
            rb_radio_field(ln, 1, out->name, sizeof out->name);
        else if (rb_str_eq(key, "author"))
            rb_radio_field(ln, 1, out->author, sizeof out->author);
        else if (rb_str_eq(key, "licence"))
            rb_radio_field(ln, 1, out->licence, sizeof out->licence);
        else if (rb_str_eq(key, "version"))
            rb_radio_field(ln, 1, out->version, sizeof out->version);
        else if (rb_str_eq(key, "description"))
            rb_radio_field(ln, 1, out->description, sizeof out->description);
        else if (rb_str_eq(key, "installed")) {
            char v[8];
            if (rb_radio_field(ln, 1, v, sizeof v))
                out->installed = rb_str_eq(v, "1");
        } else if (rb_str_eq(key, "size")) {
            if (rb_radio_field(ln, 1, out->size_text, sizeof out->size_text))
                out->bytes = parse_u32(out->size_text);
        }
    }
    set_notice(m, "");
    return 1;
}

/* Start `op` with request `id` as a job, wait with progress, and take the
 * made file's name and size. 1 on success, 0 with m->notice on failure. */
static int run_file_job(struct theme_model *m, enum rb_radio_op op, const char *id,
                        struct theme_file *f,
                        int (*progress)(const struct rb_radio_job *job, void *ctx),
                        void *ctx)
{
    int state;

    if (!m || !f || !id || !id[0])
        return 0;
    rb_mem_zero(f, (uint32_t)sizeof *f);
    state = rb_radio_job_start(&f->job, op, id, reply, (uint32_t)sizeof reply);
    if (state < 0) {
        set_notice(m, "Update Iridium on your Y2, then try again.");
        return 0;
    }
    if (state == 0) {
        if (!rb_radio_error_detail(reply, m->notice, sizeof m->notice))
            set_notice(m, "Themes failed");
        return 0;
    }
    while (state > 0) {
        state = rb_radio_job_look(&f->job, reply, (uint32_t)sizeof reply);
        if (state > 0 && !progress(&f->job, ctx)) {
            rb_radio_job_stop(&f->job);
            set_notice(m, "");
            return 0;
        }
    }
    if (state < 0) {
        note_error(m, RB_RADIO_FAILED, reply);
    } else if (rb_radio_job_file(reply, f->name, (uint32_t)sizeof f->name, &f->bytes)) {
        set_notice(m, "");
        return 1;
    } else if (!rb_radio_error_detail(reply, m->notice, sizeof m->notice)) {
        set_notice(m, "Themes failed");
    }
    rb_radio_job_stop(&f->job);
    return 0;
}

int theme_preview(struct theme_model *m, const char *id, struct theme_file *f,
                  int (*progress)(const struct rb_radio_job *job, void *ctx),
                  void *ctx)
{
    return run_file_job(m, RB_OP_THEMES_PREVIEW, id, f, progress, ctx);
}

int theme_get(struct theme_model *m, const char *id, struct theme_file *f,
              int (*progress)(const struct rb_radio_job *job, void *ctx),
              void *ctx)
{
    return run_file_job(m, RB_OP_THEMES_GET, id, f, progress, ctx);
}

int theme_read_preview(const struct theme_file *f, uint8_t *out)
{
    if (!f || !out || f->bytes < THEME_PREVIEW_BYTES)
        return 0;
    return rb_radio_job_read(&f->job, 0, out, THEME_PREVIEW_BYTES);
}

/* Allowed member path below .rockbox: no absolute path, no "..", and the
 * first folder one of the five a theme uses. */
static int rel_ok(const char *rel)
{
    uint32_t i;
    int ok_dir = 0;

    if (!rel || !rel[0] || rel[0] == '/')
        return 0;
    for (i = 0; rel[i]; i++) {
        if (rel[i] == '\\')
            return 0;
        if (rel[i] == '.' && rel[i + 1] == '.')
            return 0;
        if (rel[i] == '/' && i == 0)
            return 0;
    }
    if (rel[0] == 'w' && rel[1] == 'p' && rel[2] == 's' && rel[3] == '/')
        ok_dir = 1;
    else if (rel[0] == 't' && rel[1] == 'h' && rel[2] == 'e' && rel[3] == 'm'
             && rel[4] == 'e' && rel[5] == 's' && rel[6] == '/')
        ok_dir = 1;
    else if (rel[0] == 'f' && rel[1] == 'o' && rel[2] == 'n' && rel[3] == 't'
             && rel[4] == 's' && rel[5] == '/')
        ok_dir = 1;
    else if (rel[0] == 'i' && rel[1] == 'c' && rel[2] == 'o' && rel[3] == 'n'
             && rel[4] == 's' && rel[5] == '/')
        ok_dir = 1;
    else if (rel[0] == 'b' && rel[1] == 'a' && rel[2] == 'c' && rel[3] == 'k'
             && rel[4] == 'd' && rel[5] == 'r' && rel[6] == 'o' && rel[7] == 'p'
             && rel[8] == 's' && rel[9] == '/')
        ok_dir = 1;
    return ok_dir;
}

/* Create every folder on the way to `path` (for example /.rockbox/wps/X). */
static void mkdir_parents(char *path)
{
    uint32_t i;

    for (i = 1; path[i]; i++) {
        if (path[i] == '/') {
            path[i] = 0;
            rb->mkdir(path);
            path[i] = '/';
        }
    }
}

/* Find "\nD\n" in hdr[0..have): returns the position of the 'D', or -1. */
static int find_data_marker(uint32_t have)
{
    uint32_t i;

    if (have < 9u)
        return -1;
    for (i = 8u; i + 2u < have; i++) {
        if (hdr[i] == '\n' && hdr[i + 1u] == 'D' && hdr[i + 2u] == '\n')
            return (int)(i + 1u);
    }
    return -1;
}

static int same_file(const struct theme_file *f, const char *path, uint32_t off, uint32_t size)
{
    int fd = rb->open(path, RB_O_RDONLY);
    uint32_t done = 0;

    if (fd < 0)
        return 0;
    if (rb->lseek(fd, 0, 2) != (long)size) {
        rb->close(fd);
        return 0;
    }
    rb->lseek(fd, 0, 0);
    while (done < size) {
        uint32_t n = size - done < THEME_CHUNK ? size - done : THEME_CHUNK;
        long got = rb->read(fd, other, (size_t)n);
        if (got != (long)n || !rb_radio_job_read(&f->job, off + done, chunk, n)) {
            rb->close(fd);
            return 0;
        }
        for (uint32_t i = 0; i < n; i++)
            if (other[i] != chunk[i]) {
                rb->close(fd);
                return 0;
            }
        done += n;
    }
    rb->close(fd);
    return 1;
}

static int write_from_job(const struct theme_file *f, const char *path, uint32_t off, uint32_t size)
{
    int fd = rb->creat(path, 0666);
    uint32_t done = 0;

    if (fd < 0)
        return 0;
    while (done < size) {
        uint32_t n = size - done < THEME_CHUNK ? size - done : THEME_CHUNK;
        if (!rb_radio_job_read(&f->job, off + done, chunk, n) ||
            rb->write(fd, chunk, (size_t)n) != (long)n)
            break;
        done += n;
    }
    if (rb->close(fd) != 0 || done != size) {
        rb->remove(path);
        return 0;
    }
    return 1;
}

int theme_install(struct theme_model *m, const char *id, const struct theme_file *f,
                  struct theme_install_result *res)
{
    uint32_t have = 0, pos, data_off = 0, data_len = 0, want, i;
    char path[THEME_REL_LEN + 32u];
    int mark;

    if (!m || !f || !res || !id)
        return 0;
    rb_mem_zero(res, (uint32_t)sizeof *res);
    entry_count = 0;

    /* Read the container's text header, up to its D line. */
    while (have < THEME_HDR_MAX && have < f->bytes) {
        want = f->bytes - have;
        if (want > 4096u)
            want = 4096u;
        if (have + want > THEME_HDR_MAX)
            want = THEME_HDR_MAX - have;
        if (!rb_radio_job_read(&f->job, have, hdr + have, want))
            break;
        have += want;
        if (find_data_marker(have) >= 0)
            break;
    }
    mark = find_data_marker(have);
    if (mark < 0 || have < 9u || hdr[0] != 'I' || hdr[1] != 'R' || hdr[2] != 'T'
        || hdr[3] != 'H' || hdr[4] != 'E' || hdr[5] != 'M' || hdr[6] != 'E'
        || hdr[7] != '1' || hdr[8] != '\n') {
        set_notice(m, "The theme file is damaged.");
        return 0;
    }
    data_off = (uint32_t)mark + 2u;

    /* Parse F<TAB>size<TAB>relpath lines up to the D line. */
    pos = 9u;
    while (pos < (uint32_t)mark) {
        uint32_t end = pos, rel_len = 0;

        while (end < (uint32_t)mark && hdr[end] != '\n')
            end++;
        if (end <= pos)
            break;
        if (hdr[pos] != 'F' || hdr[pos + 1u] != '\t') {
            set_notice(m, "The theme file is damaged.");
            return 0;
        }
        {
            uint32_t at = pos + 2u, sz = 0;
            if (entry_count >= THEME_FILES_MAX) {
                set_notice(m, "This theme has too many files.");
                return 0;
            }
            while (at < end && hdr[at] != '\t') {
                if (hdr[at] < '0' || hdr[at] > '9') {
                    set_notice(m, "The theme file is damaged.");
                    return 0;
                }
                sz = sz * 10u + (uint32_t)(hdr[at] - '0');
                at++;
            }
            if (at >= end || at + 1u > end) {
                set_notice(m, "The theme file is damaged.");
                return 0;
            }
            at++;
            while (at < end && rel_len + 1u < THEME_REL_LEN)
                entries[entry_count].rel[rel_len++] = (char)hdr[at++];
            entries[entry_count].rel[rel_len] = 0;
            if (at != end || !rel_ok(entries[entry_count].rel)) {
                set_notice(m, "The theme has an unsafe file name.");
                return 0;
            }
            entries[entry_count].size = sz;
            entries[entry_count].off = data_len;
            data_len += sz;
            entry_count++;
        }
        pos = end + 1u;
    }
    res->files = entry_count;
    if (data_off + data_len > f->bytes) {
        set_notice(m, "The theme file is damaged.");
        return 0;
    }

    for (i = 0; i < entry_count; i++) {
        uint32_t off = data_off + entries[i].off;

        rb_str_copy(path, (uint32_t)sizeof path, "/.rockbox/");
        rb_str_add(path, (uint32_t)sizeof path, entries[i].rel);
        mkdir_parents(path);
        {
            const char *rel = entries[i].rel;
            uint32_t len = 0;

            while (rel[len])
                len++;
            if (len > 11u && rel[0] == 't' && rel[1] == 'h' && rel[2] == 'e'
                && rel[3] == 'm' && rel[4] == 'e' && rel[5] == 's' && rel[6] == '/'
                && rel[len - 4u] == '.' && rel[len - 3u] == 'c'
                && rel[len - 2u] == 'f' && rel[len - 1u] == 'g') {
                /* themes/<name>.cfg: remember it for "Use this theme now?" */
                if (!res->have_cfg) {
                    res->have_cfg = 1;
                    rb_str_copy(res->cfg_rel, (uint32_t)sizeof res->cfg_rel, rel);
                    res->cfg_off = off;
                    res->cfg_size = entries[i].size;
                }
            }
        }
        if (rb->file_exists(path)) {
            if (same_file(f, path, off, entries[i].size)) {
                res->same++;
            } else {
                res->kept++;
            }
            continue;
        }
        if (write_from_job(f, path, off, entries[i].size)) {
            res->installed++;
        } else {
            res->failed++;
        }
    }

    /* Installed marker, checked by iridium-themes list. */
    {
        char rel[THEME_REL_LEN + 40u];
        char text[THEME_ID_LEN + 2u];
        int fd;

        rb_str_copy(rel, (uint32_t)sizeof rel, "/.rockbox/themes/.iridium-theme-");
        rb_str_add(rel, (uint32_t)sizeof rel, id);
        mkdir_parents(rel);
        fd = rb->creat(rel, 0666);
        if (fd >= 0) {
            rb_str_copy(text, (uint32_t)sizeof text, id);
            rb_str_add(text, (uint32_t)sizeof text, "\n");
            rb->write(fd, text, rb_str_len(text));
            rb->close(fd);
        }
    }
    rb->reload_directory();
    if (res->failed) {
        set_notice(m, "Some files could not be saved.");
        return 0;
    }
    set_notice(m, "");
    return 1;
}

int theme_use_config(const struct theme_file *f, const struct theme_install_result *res)
{
    char old[THEME_CFG_MAX];
    int fd, n;
    long size;

    if (!f || !res || !res->have_cfg || !res->cfg_size)
        return 0;
    /* Keep the owner's current config once, under a name Rockbox ignores. */
    if (!rb->file_exists("/.rockbox/config.cfg.before-iridium-theme")) {
        fd = rb->open("/.rockbox/config.cfg", RB_O_RDONLY);
        if (fd >= 0) {
            n = 0;
            while (n < (int)sizeof old) {
                long got = rb->read(fd, old + n, (size_t)((int)sizeof old - n));
                if (got <= 0)
                    break;
                n += (int)got;
            }
            rb->close(fd);
            if (n > 0) {
                int out = rb->creat("/.rockbox/config.cfg.before-iridium-theme", 0666);
                if (out >= 0) {
                    rb->write(out, old, (size_t)n);
                    rb->close(out);
                }
            }
        }
    }
    /* The theme's own cfg, from the job file, becomes config.cfg. */
    fd = rb->creat("/.rockbox/config.cfg", 0666);
    if (fd < 0)
        return 0;
    size = (long)res->cfg_size;
    {
        long done = 0;
        while (done < size) {
            long take = size - done < (long)THEME_CHUNK ? size - done : (long)THEME_CHUNK;
            if (!rb_radio_job_read(&f->job, res->cfg_off + (uint32_t)done, chunk, (uint32_t)take) ||
                rb->write(fd, chunk, (size_t)take) != take)
                break;
            done += take;
        }
        rb->close(fd);
        if (done != size) {
            rb->remove("/.rockbox/config.cfg");
            return 0;
        }
    }
    rb->reload_directory();
    return 1;
}
