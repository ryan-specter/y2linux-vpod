/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host unit and UI tests for themes_model.c and themes.c.
 *
 * Mocks hypercall 0x101 (ops 42..45 and jobs 29..32), Rockbox's plugin API,
 * a small in-memory file system and the wheel/action queue. Covers: list and
 * info parsing, paging, preview bits, container parsing and install (new,
 * identical and different existing files, unsafe paths), the marker, the
 * "Use this theme" config copy with backup, and one full plugin_start() flow
 * from the list to install and leave. */

#include "rb_api.h"
#include "rb_radio.h"
#include "themes_model.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail_count;
#define check(c, name) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", name); fail_count++; } } while (0)

/* ---------- hypercall mock ---------- */

static char g_list_reply[8192];
static char g_info_reply[4096];
static const char *g_list_reply2;      /* used for calls after the first */
static int g_list_calls;
static uint8_t g_job_data[65536];
static int g_job_size;
static int g_preview_size;
static int g_job_looks;
static int g_job_started;
static uint32_t g_last_op;
static char g_last_req[256];
static uint32_t g_start_op;
static char g_start_req[256];
static uint8_t g_preview_bits[THEME_PREVIEW_BYTES];

static void set_preview(const uint8_t *bits, int size)
{
    memcpy(g_preview_bits, bits, (size_t)size);
    g_preview_size = size;
}

int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    char *dst = (char *)b->reply;
    const char *src = (const char *)b->request;
    char req[256] = "";
    const char *rep = "ok\n";
    size_t n;

    if (src && b->request_len) {
        n = b->request_len < sizeof req - 1 ? b->request_len : sizeof req - 1;
        memcpy(req, src, n);
        req[n] = 0;
    }
    g_last_op = b->op;
    snprintf(g_last_req, sizeof g_last_req, "%s", req);

    switch (b->op) {
    case RB_OP_THEMES_LIST:
        g_list_calls++;
        if (g_list_calls > 1 && g_list_reply2)
            rep = g_list_reply2;
        else
            rep = g_list_reply;
        break;
    case RB_OP_THEMES_INFO:
        rep = g_info_reply;
        break;
    case RB_OP_JOB_START:
        g_job_started++;
        g_job_looks = 0;
        g_start_op = g_last_op;
        snprintf(g_start_req, sizeof g_start_req, "%s", req);
        rep = "ok\t7\n";
        break;
    case RB_OP_JOB_LOOK:
        g_job_looks++;
        if (g_job_looks == 1) {
            rep = "run\t50\t5\t10\t1\t1\tWorking\n";
        } else {
            static char done[64];
            snprintf(done, sizeof done, "ok\t7.theme\t%d\n",
                     strncmp(g_start_req, "44", 2) == 0 ? g_preview_size : g_job_size);
            rep = done;
        }
        break;
    case RB_OP_JOB_STOP:
        rep = "ok\n";
        break;
    case RB_OP_JOB_READ: {
        unsigned long off = strtoul(strchr(req, '\t') + 1, NULL, 10);
        size_t want = b->reply_size;
        const uint8_t *src_data = strncmp(g_start_req, "44", 2) == 0 ? g_preview_bits : g_job_data;
        int src_size = strncmp(g_start_req, "44", 2) == 0 ? g_preview_size : g_job_size;
        if (off >= (unsigned long)src_size) {
            dst[0] = 0;
            return 0;
        }
        if (want > (size_t)(src_size - (int)off))
            want = (size_t)(src_size - (int)off);
        memcpy(dst, src_data + off, want);
        return (int)want;
    }
    default:
        rep = "error\tunknown op\n";
        break;
    }
    if (dst && b->reply_size) {
        n = strlen(rep);
        if (n >= b->reply_size)
            n = b->reply_size - 1;
        memcpy(dst, rep, n);
        dst[n] = 0;
    }
    return 0;
}

/* ---------- in-memory Rockbox drive ---------- */

#define FS_MAX 32
#define FS_FILE 16384
struct fs_file {
    int used;
    char path[160];
    uint32_t len;
    uint32_t pos;
    uint8_t data[FS_FILE];
};
static struct fs_file g_fs[FS_MAX];

static struct fs_file *fs_find(const char *path)
{
    for (int i = 0; i < FS_MAX; i++)
        if (g_fs[i].used && strcmp(g_fs[i].path, path) == 0)
            return &g_fs[i];
    return NULL;
}

static void fs_put(const char *path, const void *data, uint32_t len)
{
    struct fs_file *f = fs_find(path);
    if (!f) {
        for (int i = 0; i < FS_MAX; i++)
            if (!g_fs[i].used) { f = &g_fs[i]; break; }
    }
    if (!f) { fprintf(stderr, "FS full\n"); exit(2); }
    f->used = 1;
    snprintf(f->path, sizeof f->path, "%s", path);
    f->len = len;
    if (data)
        memcpy(f->data, data, len);
}

static bool mock_file_exists(const char *path) { return fs_find(path) != NULL; }

static int mock_open(const char *path, int oflag, ...)
{
    struct fs_file *f = fs_find(path);
    (void)oflag;
    if (!f)
        return -1;
    f->pos = 0;
    return (int)(f - g_fs);
}

static int mock_creat(const char *path, unsigned mode)
{
    struct fs_file *f = fs_find(path);
    (void)mode;
    if (!f) {
        for (int i = 0; i < FS_MAX; i++)
            if (!g_fs[i].used) { f = &g_fs[i]; break; }
    }
    if (!f)
        return -1;
    memset(f, 0, sizeof *f);
    f->used = 1;
    snprintf(f->path, sizeof f->path, "%s", path);
    return (int)(f - g_fs);
}

static int mock_close(int fd) { (void)fd; return 0; }

static long mock_read(int fd, void *buf, size_t n)
{
    struct fs_file *f = &g_fs[fd];
    uint32_t have = f->len - f->pos;
    if (n > have)
        n = have;
    memcpy(buf, f->data + f->pos, n);
    f->pos += (uint32_t)n;
    return (long)n;
}

static long mock_lseek(int fd, long off, int whence)
{
    struct fs_file *f = &g_fs[fd];
    if (whence == 2)
        return (long)f->len;
    if (off <= (long)f->len)
        f->pos = (uint32_t)off;
    return (long)f->pos;
}

static long mock_write(int fd, const void *buf, size_t n)
{
    struct fs_file *f = &g_fs[fd];
    if (f->len + n > FS_FILE)
        return -1;
    memcpy(f->data + f->len, buf, n);
    f->len += (uint32_t)n;
    return (long)n;
}

static int mock_remove(const char *path)
{
    struct fs_file *f = fs_find(path);
    if (f)
        f->used = 0;
    return f ? 0 : -1;
}

static int mock_mkdir(const char *path) { (void)path; return 0; }
static void mock_reload_directory(void) {}

/* ---------- other Rockbox API mocks ---------- */

static int g_menu_yes;      /* number of YES answers left */
static int g_last_yesno;
static char g_splash_text[512];
static int g_splash_calls;
static int g_progress_calls;

static void mock_splash(int ticks, const char *str)
{
    (void)ticks;
    g_splash_calls++;
    snprintf(g_splash_text, sizeof g_splash_text, "%s", str ? str : "");
}

static void mock_splashf(int ticks, const char *fmt, ...)
{
    va_list ap;
    (void)ticks;
    g_splash_calls++;
    va_start(ap, fmt);
    vsnprintf(g_splash_text, sizeof g_splash_text, fmt, ap);
    va_end(ap);
}

static void mock_splash_progress(int cur, int total, const char *fmt, ...)
{
    va_list ap;
    (void)cur;
    (void)total;
    g_progress_calls++;
    va_start(ap, fmt);
    vsnprintf(g_splash_text, sizeof g_splash_text, fmt, ap);
    va_end(ap);
}

static enum rb_yesno_res mock_yesno(const struct rb_text_message *m,
                                    const struct rb_text_message *y,
                                    const struct rb_text_message *n)
{
    (void)y;
    (void)n;
    if (m && m->nb_lines && m->message_lines && m->message_lines[0])
        snprintf(g_splash_text, sizeof g_splash_text, "%s", m->message_lines[0]);
    g_last_yesno++;
    return g_menu_yes-- > 0 ? RB_YESNO_YES : RB_YESNO_NO;
}

/* drawn text and pixels of the custom pages */
static char g_texts[32][128];
static int g_text_count;
static int g_fillrects;
static int g_putsxy;
static unsigned g_fg = 1, g_bg = 0;
static void mock_clear(void) { g_text_count = 0; g_putsxy = 0; }
static void mock_update(void) {}
static int mock_getstringsize(const unsigned char *s, int *w, int *h)
{
    *w = (int)strlen((const char *)s) * 6;
    *h = 8;
    return 0;
}
static void mock_putsxy(int x, int y, const unsigned char *s)
{
    (void)x;
    (void)y;
    g_putsxy++;
    if (g_text_count < 32) {
        snprintf(g_texts[g_text_count], sizeof g_texts[0], "%s", (const char *)s);
        g_text_count++;
    }
}
static void mock_fillrect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; g_fillrects++; }
static unsigned mock_get_fg(void) { return g_fg; }
static unsigned mock_get_bg(void) { return g_bg; }
static void mock_set_fg(unsigned c) { g_fg = c; }
static void mock_set_bg(unsigned c) { g_bg = c; }

/* synclist mock */
static rb_list_get_name_fn g_cb;
static rb_list_get_icon_fn g_icon_cb;
static int g_nb, g_sel;
static char g_rows[64][160];
static int g_rows_n;
static void mock_synclist_init(struct rb_gui_synclist *l, rb_list_get_name_fn cb,
                               void *data, bool scroll, int size, void *parent)
{
    (void)l; (void)data; (void)scroll; (void)size; (void)parent;
    g_cb = cb;
}
static void mock_synclist_set_nb_items(struct rb_gui_synclist *l, int n) { (void)l; g_nb = n; }
static void mock_synclist_set_icon_callback(struct rb_gui_synclist *l, rb_list_get_icon_fn cb)
{ (void)l; g_icon_cb = cb; }
static void mock_synclist_set_title(struct rb_gui_synclist *l, const char *t, enum rb_themable_icons i)
{ (void)l; (void)t; (void)i; }
static void mock_synclist_select_item(struct rb_gui_synclist *l, int i) { (void)l; g_sel = i; }
static int mock_synclist_get_sel_pos(struct rb_gui_synclist *l) { (void)l; return g_sel; }
static void mock_synclist_draw(struct rb_gui_synclist *l)
{
    char buf[160];
    (void)l;
    g_rows_n = 0;
    for (int i = 0; i < g_nb && i < 64; i++) {
        buf[0] = 0;
        if (g_cb) g_cb(i, NULL, buf, sizeof buf);
        if (g_icon_cb) (void)g_icon_cb(i, NULL);
        snprintf(g_rows[g_rows_n], sizeof g_rows[0], "%s", buf);
        g_rows_n++;
    }
}
static bool mock_synclist_do_button(struct rb_gui_synclist *l, int *action)
{
    (void)l;
    if (*action == RB_ACTION_STD_NEXT || *action == RB_ACTION_STD_NEXTREPEAT) {
        g_sel = g_nb > 0 ? (g_sel + 1) % g_nb : 0;
        return true;
    }
    if (*action == RB_ACTION_STD_PREV || *action == RB_ACTION_STD_PREVREPEAT) {
        g_sel = g_nb > 0 ? (g_sel + g_nb - 1) % g_nb : 0;
        return true;
    }
    return false;
}

/* action queue (get_action) */
static int g_actions[64];
static int g_action_n, g_action_at;
static int mock_get_action(int context, int timeout) { (void)context; (void)timeout; return g_action_at < g_action_n ? g_actions[g_action_at++] : RB_ACTION_STD_CANCEL; }
static long mock_default_event_handler(long e) { (void)e; return 0; }
static int mock_snprintf(char *b, size_t s, const char *f, ...)
{
    va_list ap; int r;
    va_start(ap, f); r = vsnprintf(b, s, f, ap); va_end(ap);
    return r;
}

static struct rb_plugin_api mock_api = {
    .splash = mock_splash,
    .splashf = mock_splashf,
    .splash_progress = mock_splash_progress,
    .lcd_update = mock_update,
    .lcd_clear_display = mock_clear,
    .lcd_getstringsize = mock_getstringsize,
    .lcd_putsxy = mock_putsxy,
    .lcd_fillrect = mock_fillrect,
    .lcd_set_foreground = mock_set_fg,
    .lcd_get_foreground = mock_get_fg,
    .lcd_set_background = mock_set_bg,
    .lcd_get_background = mock_get_bg,
    .gui_synclist_init = mock_synclist_init,
    .gui_synclist_set_nb_items = mock_synclist_set_nb_items,
    .gui_synclist_set_icon_callback = mock_synclist_set_icon_callback,
    .gui_synclist_set_title = mock_synclist_set_title,
    .gui_synclist_select_item = mock_synclist_select_item,
    .gui_synclist_get_sel_pos = mock_synclist_get_sel_pos,
    .gui_synclist_draw = mock_synclist_draw,
    .gui_synclist_do_button = mock_synclist_do_button,
    .gui_syncyesno_run = mock_yesno,
    .get_action = mock_get_action,
    .default_event_handler = mock_default_event_handler,
    .open = mock_open,
    .creat = mock_creat,
    .close = mock_close,
    .read = mock_read,
    .lseek = mock_lseek,
    .write = mock_write,
    .remove = mock_remove,
    .reload_directory = mock_reload_directory,
    .file_exists = mock_file_exists,
    .mkdir = mock_mkdir,
    .snprintf = mock_snprintf,
    .memset = memset,
    .memcpy = memcpy,
};
const struct rb_plugin_api *rb = &mock_api;

enum rb_plugin_status plugin_start(const void *parameter);

/* ---------- helpers ---------- */

static int no_cancel(const struct rb_radio_job *job, void *ctx)
{
    (void)ctx;
    return job->id == 7;
}

int main(void)
{
    static struct theme_model m;
    static struct theme_info info;
    static struct theme_file file;
    static struct theme_install_result res;
    uint8_t preview[THEME_PREVIEW_BYTES];
    static uint8_t container[4096];
    int container_len;
    {
        const char *h = "IRTHEME1\n"
                        "F\t12\tthemes/Beta.cfg\n"
                        "F\t16\twps/Beta/Beta.wps\n"
                        "D\n";
        const char *c1 = "wps: Beta\n!s";
        static const uint8_t c2[16] = "kin data here!\n";
        container_len = 0;
        memcpy(container + container_len, h, strlen(h)); container_len += (int)strlen(h);
        memcpy(container + container_len, c1, 12); container_len += 12;
        memcpy(container + container_len, c2, 16); container_len += 16;
    }

    rb = &mock_api;

    /* list */
    snprintf(g_list_reply, sizeof g_list_reply,
             "1001\tAlpha\tAnn Author\t1234\t0\n"
             "1002\tBeta\tBea Writer\t99\t1\n"
             "ok\t120\n");
    theme_model_init(&m);
    check(theme_list(&m, 0) == 1, "list ok");
    check(g_last_op == RB_OP_THEMES_LIST, "list op 42");
    check(m.count == 2 && m.total == 120, "list counts");
    check(strcmp(m.items[0].id, "1001") == 0 && m.items[0].bytes == 1234, "item 1001 parsed");
    check(strcmp(m.items[1].author, "Bea Writer") == 0 && m.items[1].installed == 1, "item 1002 parsed");
    check(theme_list(&m, 50) == 1 && strcmp(g_last_req, "50") == 0, "list offset request");

    /* list error */
    snprintf(g_list_reply, sizeof g_list_reply, "error\tNo internet.\n");
    check(theme_list(&m, 0) == 0, "list error returns 0");
    check(strcmp(m.notice, "No internet.") == 0, "list error detail");

    /* info */
    snprintf(g_info_reply, sizeof g_info_reply,
             "name\tBeta\n"
             "author\tBea Writer\n"
             "licence\tCC-BY-SA 4.0\n"
             "version\t1.7\n"
             "size\t4567\n"
             "installed\t0\n"
             "description\tA nice theme.\n"
             "ok\n");
    check(theme_info(&m, "1002", &info) == 1, "info ok");
    check(g_last_op == RB_OP_THEMES_INFO && strcmp(g_last_req, "1002") == 0, "info op 43");
    check(strcmp(info.name, "Beta") == 0 && strcmp(info.licence, "CC-BY-SA 4.0") == 0, "info fields");
    check(info.bytes == 4567 && info.installed == 0, "info size/installed");
    check(strcmp(info.description, "A nice theme.") == 0, "info description");

    /* preview job: TWO looks, the first run, the second makes the file */
    for (int i = 0; i < THEME_PREVIEW_BYTES; i++)
        preview[i] = (uint8_t)(i * 7 + 1);
    preview[0] = 0x80; preview[1] = 0x00;
    set_preview(preview, THEME_PREVIEW_BYTES);
    check(theme_preview(&m, "1002", &file, no_cancel, NULL) == 1, "preview job ok");
    check(g_start_op == RB_OP_JOB_START && strncmp(g_start_req, "44\t1002", 7) == 0, "preview job op 44");
    check(file.bytes == THEME_PREVIEW_BYTES, "preview size");
    {
        uint8_t got[THEME_PREVIEW_BYTES];
        check(theme_read_preview(&file, got) == 1, "read preview");
        check(memcmp(got, preview, 16) == 0, "preview bytes");
    }
    rb_radio_job_stop(&file.job);

    /* container install from a job (op 45) into an empty drive */
    memset(g_fs, 0, sizeof g_fs);
    memcpy(g_job_data, container, (size_t)container_len);
    g_job_size = container_len;
    g_job_looks = 0;
    check(theme_get(&m, "1002", &file, no_cancel, NULL) == 1, "get job ok");
    check(g_start_op == RB_OP_JOB_START && strncmp(g_start_req, "45\t1002", 7) == 0, "get job op 45");
    check(theme_install(&m, "1002", &file, &res) == 1, "install ok");
    check(res.files == 2 && res.installed == 2 && res.kept == 0 && res.failed == 0, "install counts");
    check(res.have_cfg == 1 && strcmp(res.cfg_rel, "themes/Beta.cfg") == 0, "cfg remembered");
    {
        struct fs_file *f = fs_find("/.rockbox/themes/Beta.cfg");
        check(f && f->len == 12 && memcmp(f->data, "wps: Beta\n!s", 12) == 0, "cfg installed");
        f = fs_find("/.rockbox/wps/Beta/Beta.wps");
        check(f && f->len == 16 && memcmp(f->data, "kin data here!\n", 15) == 0, "wps installed");
        f = fs_find("/.rockbox/themes/.iridium-theme-1002");
        check(f && f->len == 5, "installed marker written");
    }
    rb_radio_job_stop(&file.job);

    /* identical existing file counts as same; a different one is kept */
    g_job_looks = 0;
    check(theme_get(&m, "1002", &file, no_cancel, NULL) == 1, "second get job ok");
    check(theme_install(&m, "1002", &file, &res) == 1, "second install ok");
    check(res.installed == 0 && res.same == 2 && res.kept == 0, "second install all same");
    fs_put("/.rockbox/wps/Beta/Beta.wps", "owner's own file", 16);
    g_job_looks = 0;
    check(theme_get(&m, "1002", &file, no_cancel, NULL) == 1, "third get job ok");
    check(theme_install(&m, "1002", &file, &res) == 1, "third install ok");
    check(res.installed == 0 && res.kept == 1 && res.same == 1, "different file kept");
    {
        struct fs_file *f = fs_find("/.rockbox/wps/Beta/Beta.wps");
        check(f && memcmp(f->data, "owner's own file", 16) == 0, "kept file not overwritten");
    }
    /* Use this theme now: config.cfg becomes the theme cfg; old saved once */
    fs_put("/.rockbox/config.cfg", "old config", 10);
    check(theme_use_config(&file, &res) == 1, "use config ok");
    {
        struct fs_file *f = fs_find("/.rockbox/config.cfg");
        check(f && f->len == 12 && memcmp(f->data, "wps: Beta\n!s", 12) == 0, "config replaced by theme cfg");
        f = fs_find("/.rockbox/config.cfg.before-iridium-theme");
        check(f && f->len == 10 && memcmp(f->data, "old config", 10) == 0, "old config backed up");
    }
    rb_radio_job_stop(&file.job);

    /* unsafe relpath in the container is refused */
    {
        const char *bad = "IRTHEME1\n"
                          "F\t4\t../evil.cfg\n"
                          "D\n"
                          "evil";
        memcpy(g_job_data, bad, strlen(bad));
        g_job_size = (int)strlen(bad);
        g_job_looks = 0;
        check(theme_get(&m, "1002", &file, no_cancel, NULL) == 1, "bad get job ok");
        check(theme_install(&m, "1002", &file, &res) == 0, "unsafe rel refused");
        check(strstr(m.notice, "unsafe") != NULL, "unsafe notice");
        check(!fs_find("/evil.cfg"), "nothing written outside .rockbox");
        rb_radio_job_stop(&file.job);
    }

    /* ---- full plugin flow: list -> details -> picture -> install -> config ---- */
    memset(g_fs, 0, sizeof g_fs);
    fs_put("/.rockbox/config.cfg", "old user config", 15);
    memcpy(g_job_data, container, (size_t)container_len);
    g_job_size = container_len;
    g_job_looks = 0;
    g_list_calls = 0;
    g_list_reply2 = NULL;
    snprintf(g_list_reply, sizeof g_list_reply,
             "1002\tBeta\tBea Writer\t99\t0\n"
             "ok\t1\n");
    snprintf(g_info_reply, sizeof g_info_reply,
             "name\tBeta\n"
             "author\tBea Writer\n"
             "licence\tCC-BY-SA 4.0\n"
             "version\t1.7\n"
             "size\t4567\n"
             "installed\t0\n"
             "description\tA nice theme for the test.\n"
             "ok\n");
    set_preview(preview, THEME_PREVIEW_BYTES);
    /* actions: select theme (OK), preview job poll (NONE), install confirm
     * (OK), get job poll (NONE), picture page toggle (NEXT), back (NEXT),
     * leave details (MENU), leave list (CANCEL). */
    g_actions[0] = RB_ACTION_STD_OK;
    g_actions[1] = RB_ACTION_NONE;
    g_actions[2] = RB_ACTION_STD_OK;
    g_actions[3] = RB_ACTION_NONE;
    g_actions[4] = RB_ACTION_STD_NEXT;
    g_actions[5] = RB_ACTION_STD_NEXT;
    g_actions[6] = RB_ACTION_STD_MENU;
    g_actions[7] = RB_ACTION_STD_CANCEL;
    g_action_n = 8; g_action_at = 0;
    g_menu_yes = 2; /* install? yes; make it your theme? yes */
    g_splash_calls = 0; g_progress_calls = 0; g_fillrects = 0; g_text_count = 0;
    check(plugin_start(NULL) == RB_PLUGIN_OK, "plugin flow leaves cleanly");
    check(g_job_started >= 2, "plugin started preview and get jobs");
    check(g_rows_n == 1 && strcmp(g_rows[0], "Beta - Bea Writer") == 0, "list row with author");
    check(g_splash_text[0] && strstr(g_splash_text, "Theme set") != NULL, "use-theme splash shown");
    check(fs_find("/.rockbox/themes/Beta.cfg") != NULL, "plugin installed the cfg");
    check(fs_find("/.rockbox/wps/Beta/Beta.wps") != NULL, "plugin installed the wps");
    {
        struct fs_file *f = fs_find("/.rockbox/config.cfg");
        check(f && memcmp(f->data, "wps: Beta\n!s", 12) == 0, "plugin set config.cfg");
        f = fs_find("/.rockbox/config.cfg.before-iridium-theme");
        check(f && memcmp(f->data, "old user config", 15) == 0, "plugin backed up config.cfg");
    }
    check(g_progress_calls >= 2, "progress shown for jobs");
    check(g_fillrects > 100, "preview picture drawn");

    if (fail_count) {
        fprintf(stderr, "test_themes: %d failed\n", fail_count);
        return 1;
    }
    puts("test_themes: ok");
    return 0;
}
