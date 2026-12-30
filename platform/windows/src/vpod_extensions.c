/* Portable host extension bridge implementation for Windows. */
#include "vpod_extensions.h"
#include "vpod_sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void vpod_ext_init(VpodExtBridge *b, uint32_t caps) {
    if (!b) return;
    b->caps = caps;
    b->youtube_ctl = getenv("VPOD_YOUTUBE_CTL");
    if (!b->youtube_ctl || !*b->youtube_ctl) b->youtube_ctl = "iridium-youtube-ctl";
    b->catalog_tool = getenv("VPOD_EXTENSION_CATALOG");
    if (!b->catalog_tool || !*b->catalog_tool) b->catalog_tool = "iridium-extension-catalog";
}

int vpod_ext_has(const VpodExtBridge *b, uint32_t cap) {
    return b && ((b->caps & cap) == cap);
}

static int run_tool(const char *tool, const char *verb, const char *arg,
                    char *out_buf, size_t out_cap) {
    if (!tool || !verb || !out_buf || out_cap == 0) return -1;
    out_buf[0] = '\0';
    if (!vpod_sync_is_safe_arg(tool) || !vpod_sync_is_safe_arg(verb)) return -1;
    if (arg && *arg && !vpod_sync_is_safe_arg(arg)) return -1;
    char cmd[1024];
    if (arg && *arg)
        snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\"", tool, verb, arg);
    else
        snprintf(cmd, sizeof cmd, "\"%s\" %s", tool, verb);
#ifdef _WIN32
    FILE *fp = _popen(cmd, "r");
#else
    FILE *fp = popen(cmd, "r");
#endif
    if (!fp) return -1;
    size_t n = fread(out_buf, 1, out_cap - 1, fp);
    out_buf[n] = '\0';
#ifdef _WIN32
    return _pclose(fp);
#else
    return pclose(fp);
#endif
}

int vpod_ext_youtube_cmd(const VpodExtBridge *b, const char *verb, const char *arg,
                         char *out_buf, size_t out_cap) {
    if (!b || !verb) return -1;
    return run_tool(b->youtube_ctl, verb, arg, out_buf, out_cap);
}

int vpod_ext_catalog_cmd(const VpodExtBridge *b, const char *verb, const char *arg,
                         char *out_buf, size_t out_cap) {
    if (!b || !verb) return -1;
    return run_tool(b->catalog_tool, verb, arg, out_buf, out_cap);
}
