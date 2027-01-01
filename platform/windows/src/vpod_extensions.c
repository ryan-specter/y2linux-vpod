/* Portable host extension bridge implementation for Windows. */
#include "vpod_extensions.h"
#include "vpod_sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

void vpod_ext_init(VpodExtBridge *b, uint32_t caps) {
    static char catalog_path[600];
    if (!b) return;
    b->caps = caps;
    b->youtube_ctl = getenv("VPOD_YOUTUBE_CTL");
    if (!b->youtube_ctl || !*b->youtube_ctl) b->youtube_ctl = "iridium-youtube-ctl";
    b->catalog_tool = getenv("VPOD_EXTENSION_CATALOG");
    if (!b->catalog_tool || !*b->catalog_tool) {
        b->catalog_tool = NULL;
#ifdef _WIN32
        char exe[MAX_PATH];
        DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe);
        if (n > 0 && n < sizeof exe) {
            char *slash = strrchr(exe, '\\');
            if (slash) {
                *slash = 0;
                snprintf(catalog_path, sizeof catalog_path, "%s\\vpod-install-ctl.cmd", exe);
                if (GetFileAttributesA(catalog_path) != INVALID_FILE_ATTRIBUTES)
                    b->catalog_tool = catalog_path;
            }
        }
#endif
        if (!b->catalog_tool) b->catalog_tool = "vpod-install-ctl.cmd";
    }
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

/* The catalog tool with two arguments (--stage KIND ID, --remove KIND ID). */
int vpod_ext_catalog_cmd2(const VpodExtBridge *b, const char *verb, const char *arg1,
                          const char *arg2, char *out_buf, size_t out_cap) {
    if (!b || !verb || !out_buf || out_cap == 0) return -1;
    out_buf[0] = '\0';
    if (!b->catalog_tool || !vpod_sync_is_safe_arg(b->catalog_tool) || !vpod_sync_is_safe_arg(verb)) return -1;
    if (arg1 && *arg1 && !vpod_sync_is_safe_arg(arg1)) return -1;
    if (arg2 && *arg2 && !vpod_sync_is_safe_arg(arg2)) return -1;
    char cmd[2048];
    if (arg2 && *arg2)
        snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" \"%s\"", b->catalog_tool, verb, arg1, arg2);
    else if (arg1 && *arg1)
        snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\"", b->catalog_tool, verb, arg1);
    else
        snprintf(cmd, sizeof cmd, "\"%s\" %s", b->catalog_tool, verb);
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
