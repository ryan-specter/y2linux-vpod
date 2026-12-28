/*
 * iridium-ctld - root host-control IPC daemon for the unprivileged Iridium
 * desktop environment.
 *
 * The LXDE desktop runs inside a chroot as unprivileged user "iridium" (gid 100)
 * without hardware, radio, ALSA/backlight sysfs, or vPod block-device access.
 * iridium-ctld listens on /run/iridium/ctl.sock (mode 0660, gid 100) and exposes
 * a strictly allowlisted tab-delimited verb protocol (no shell invocation;
 * arguments validated and passed via fork/execvp) to query and control:
 *   status | ping | volume ... | brightness ... | audio ... | bt ... |
 *   wifi ... | usb ... | vnc-mode ... | upscale on|off | video-alt on|off |
 *   library-sync | yt ...
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include "iridium-volume.h"

#define DEFAULT_SOCK        "/run/iridium/ctl.sock"
#define DEFAULT_RADIO_CTL   "/usr/bin/podium-radio-ctl"
#define DEFAULT_YT_CTL      "/usr/bin/iridium-youtube-ctl"
#define DEFAULT_LIB_CTL     "/usr/bin/iridium-library"
#define DEFAULT_RBROOT_CTL  "/usr/bin/iridium-rbroot"
#define DEFAULT_DRIVE_CTL   "/usr/bin/podium-drive"
#define DEFAULT_USB_CTL     "/usr/bin/podium-usb"
#define DEFAULT_BACKLIGHT   "/sys/class/backlight"
#define DEFAULT_STATE_DIR   "/data/iridium"
#define DEFAULT_MUTE_FILE   "/data/iridium/muted"
#define USERS_GID           100

static volatile sig_atomic_t stop_req;

static const char *g_sock = DEFAULT_SOCK;
static const char *g_radio = DEFAULT_RADIO_CTL;
static const char *g_yt = DEFAULT_YT_CTL;
static const char *g_lib = DEFAULT_LIB_CTL;
static const char *g_rbroot = DEFAULT_RBROOT_CTL;
static const char *g_drive = DEFAULT_DRIVE_CTL;
static const char *g_usb = DEFAULT_USB_CTL;
static const char *g_backlight = DEFAULT_BACKLIGHT;
static const char *g_state = DEFAULT_STATE_DIR;

static void on_stop(int sig) { (void)sig; stop_req = 1; }

static void dprintf_err(int fd, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t off = 0, len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
        while (off < len) {
            ssize_t w = write(fd, buf + off, len - off);
            if (w <= 0) break;
            off += (size_t)w;
        }
    }
}

static int write_all_fd(int fd, const char *s, size_t n)
{
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, s + off, n - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        off += (size_t)w;
    }
    return 0;
}

static int read_first_line(const char *path, char *out, size_t sz)
{
    out[0] = 0;
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    if (!fgets(out, (int)sz, f)) { fclose(f); return -1; }
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    return 0;
}

static int write_text_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "we");
    if (!f) return -1;
    fputs(text, f);
    return fclose(f) == 0 ? 0 : -1;
}

/* Reject strings containing control characters. */
static int is_safe_arg(const char *s)
{
    if (!s) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        if (*p < 0x20 || *p == 0x7f) return 0;
    return 1;
}

/* Validate strict identifier tokens (ids, fork names, digits). */
static int is_ident_arg(const char *s)
{
    if (!s || !s[0] || strlen(s) > 96) return 0;
    for (const char *p = s; *p; p++) {
        if (!isalnum((unsigned char)*p) && !strchr("._:-", *p))
            return 0;
    }
    return 1;
}

/* Parse a base-10 signed integer strictly (no whitespace, trailing junk, or overflow). */
static int parse_int(const char *s, int *out)
{
    if (!s || !s[0] || isspace((unsigned char)s[0])) return 0;
    errno = 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (errno == ERANGE || end == s || *end != '\0' || v < INT_MIN || v > INT_MAX)
        return 0;
    *out = (int)v;
    return 1;
}

/* Validate Bluetooth MAC address XX:XX:XX:XX:XX:XX. */
static int is_bt_addr(const char *s)
{
    if (!s || strlen(s) != 17) return 0;
    for (int i = 0; i < 17; i++) {
        if ((i % 3) == 2) { if (s[i] != ':') return 0; }
        else if (!isxdigit((unsigned char)s[i])) return 0;
    }
    return 1;
}

/* Detect headphone state for volume curve taper. */
static int headphones_active(void)
{
    char line[64];
    if (read_first_line("/data/podium/audio-route", line, sizeof(line)) == 0) {
        if (!strcmp(line, "speaker")) return 0;
        if (!strcmp(line, "headphones")) return 1;
    }
    for (int i = 0; i < 16; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long sw[SW_MAX / (8 * sizeof(long)) + 1];
        memset(sw, 0, sizeof(sw));
        int hp = 0;
        if (ioctl(fd, EVIOCGSW(sizeof(sw)), sw) >= 0 &&
            ((sw[SW_HEADPHONE_INSERT / (8 * sizeof(long))] >>
              (SW_HEADPHONE_INSERT % (8 * sizeof(long)))) & 1UL))
            hp = 1;
        close(fd);
        if (hp) return 1;
    }
    return 0;
}

/* Fork/exec argv[0..] directly (no shell), optionally writing stdin_text, and
 * copy captured stdout to out_buf[out_sz]. Returns child exit code or -1. */
static int run_tool(const char *stdin_text, char *out_buf, size_t out_sz, const char *const argv[])
{
    int o[2], in[2];
    if (out_buf && out_sz) out_buf[0] = 0;
    if (access(argv[0], X_OK) != 0)
        return -1;
    if (pipe2(o, O_CLOEXEC) < 0)
        return -1;
    if (pipe2(in, O_CLOEXEC) < 0) {
        close(o[0]); close(o[1]);
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(o[0]); close(o[1]);
        close(in[0]); close(in[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(in[0], STDIN_FILENO);
        dup2(o[1], STDOUT_FILENO);
        dup2(o[1], STDERR_FILENO);
        close(in[0]); close(in[1]);
        close(o[0]); close(o[1]);
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(o[1]);
    close(in[0]);
    if (pid > 0 && stdin_text) {
        write_all_fd(in[1], stdin_text, strlen(stdin_text));
        write_all_fd(in[1], "\n", 1);
    }
    close(in[1]);

    size_t len = 0;
    for (;;) {
        char tmp[1024];
        ssize_t n = read(o[0], tmp, sizeof(tmp));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (out_buf && len + 1 < out_sz) {
            size_t cp = (size_t)n;
            if (len + cp >= out_sz) cp = out_sz - len - 1;
            memcpy(out_buf + len, tmp, cp);
            len += cp;
            out_buf[len] = 0;
        }
    }
    close(o[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* Locate first backlight node under g_backlight; reads cur and max brightness. */
static int find_backlight(char *bpath, size_t bsz, int *cur, int *maxv)
{
    DIR *d = opendir(g_backlight);
    if (!d) return -1;
    struct dirent *e;
    int rc = -1;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char curp[512], maxp[512], buf[64];
        snprintf(curp, sizeof(curp), "%s/%s/brightness", g_backlight, e->d_name);
        snprintf(maxp, sizeof(maxp), "%s/%s/max_brightness", g_backlight, e->d_name);
        if (read_first_line(curp, buf, sizeof(buf)) == 0) {
            int c = atoi(buf), m = 255;
            if (read_first_line(maxp, buf, sizeof(buf)) == 0 && atoi(buf) > 0)
                m = atoi(buf);
            snprintf(bpath, bsz, "%s", curp);
            if (cur) *cur = c;
            if (maxv) *maxv = m;
            rc = 0;
            break;
        }
    }
    closedir(d);
    return rc;
}

/* Resolve physical vPod drive image/device via podium-drive path (fallback mmcblk). */
static int get_vpod_drive(char *path, size_t sz)
{
    char out[256];
    const char *argv[] = { g_drive, "path", NULL };
    if (run_tool(NULL, out, sizeof(out), argv) == 0) {
        out[strcspn(out, "\r\n \t")] = 0;
        if (out[0]) {
            snprintf(path, sz, "%s", out);
            return 0;
        }
    }
    if (read_first_line("/data/podium/drive-in-use", path, sz) == 0 && path[0])
        return 0;
    return -1;
}

static int vol_read_pct(void)
{
    if (!strcmp(g_state, DEFAULT_STATE_DIR))
        return iridium_vol_load();
    char p[512], b[32];
    snprintf(p, sizeof(p), "%s/volume", g_state);
    if (read_first_line(p, b, sizeof(b)) != 0) return IRIDIUM_VOL_DEFAULT;
    return iridium_vol_clamp(atoi(b));
}

static void vol_write_pct(int pct, int muted)
{
    pct = iridium_vol_clamp(pct);
    if (!strcmp(g_state, DEFAULT_STATE_DIR)) {
        char mpath[512];
        snprintf(mpath, sizeof(mpath), "%s/muted", g_state);
        write_text_file(mpath, muted ? "1\n" : "0\n");
        iridium_vol_save(pct);
        iridium_vol_apply(muted ? 0 : pct, headphones_active());
    } else {
        char vp[512], mp[512], vb[16];
        snprintf(vp, sizeof(vp), "%s/volume", g_state);
        snprintf(mp, sizeof(mp), "%s/muted", g_state);
        snprintf(vb, sizeof(vb), "%d\n", pct);
        write_text_file(vp, vb);
        write_text_file(mp, muted ? "1\n" : "0\n");
    }
}

/* Read a persistent flag the same way podium-emulator and podium-conduit
 * do: a missing file uses the default; 0/no/false/off is off and anything
 * else is on. */
static int flag_file_on(const char *path, int on_by_default)
{
    char buf[16] = "";
    if (read_first_line(path, buf, sizeof(buf)) != 0)
        return on_by_default;
    const char *p = buf;
    while (*p == ' ' || *p == '\t')
        p++;
    int c0 = tolower((unsigned char)p[0]);
    int c1 = tolower((unsigned char)p[1]);
    if (c0 == '0' || c0 == 'n' || c0 == 'f' || (c0 == 'o' && c1 == 'f'))
        return 0;
    return 1;
}

static void handle_status(int cfd)
{
    int vol = vol_read_pct();
    char mpath[512], mtxt[16] = "0";
    snprintf(mpath, sizeof(mpath), "%s/muted", g_state);
    read_first_line(mpath, mtxt, sizeof(mtxt));
    int muted = (mtxt[0] == '1');

    char bpath[512];
    int bcur = 255, bmax = 255;
    find_backlight(bpath, sizeof(bpath), &bcur, &bmax);

    char out[1024], route[128] = "default", bt_state[128] = "off\t-", wifi_state[256] = "OFF\t\t";
    const char *rargv[] = { g_radio, "route", NULL };
    if (run_tool(NULL, out, sizeof(out), rargv) == 0 && out[0]) {
        out[strcspn(out, "\r\n")] = 0;
        snprintf(route, sizeof(route), "%.127s", out);
    }
    const char *bargv[] = { g_radio, "bt-state", NULL };
    if (run_tool(NULL, out, sizeof(out), bargv) == 0 && out[0]) {
        out[strcspn(out, "\r\n")] = 0;
        snprintf(bt_state, sizeof(bt_state), "%.127s", out);
    }
    const char *wargv[] = { g_radio, "wifi-state", NULL };
    if (run_tool(NULL, out, sizeof(out), wargv) == 0 && out[0]) {
        out[strcspn(out, "\r\n")] = 0;
        snprintf(wifi_state, sizeof(wifi_state), "%.255s", out);
    }

    char rb_fork[64] = "default", vnc_mode[32] = "mirror", vnc_path[512], rb_path[512];
    snprintf(rb_path, sizeof(rb_path), "%s/rb-usb-fork", g_state);
    read_first_line(rb_path, rb_fork, sizeof(rb_fork));
    snprintf(vnc_path, sizeof(vnc_path), "%s/vnc-mode", g_state);
    read_first_line(vnc_path, vnc_mode, sizeof(vnc_mode));
    char upscale_path[512];
    snprintf(upscale_path, sizeof(upscale_path), "%s/upscale", g_state);
    int upscale_on = flag_file_on(upscale_path, 1);
    /* Alternative video playback (the Linux-side decoder under the guest's
     * own OSD) is the default until RepriseOS film playback is smooth. */
    char flag_path[512];
    snprintf(flag_path, sizeof(flag_path), "%s/video-alt", g_state);
    int video_alt_on = flag_file_on(flag_path, 1);
    /* Extra Classic RAM defaults on; the GPU presenter defaults off because
     * the CPU scaler was faster on the Y2 (2026-12-20 live measurement). */
    snprintf(flag_path, sizeof(flag_path), "%s/gpu-presenter", g_state);
    int gpu_on = flag_file_on(flag_path, 0);
    snprintf(flag_path, sizeof(flag_path), "%s/extra-ram", g_state);
    int ram_on = flag_file_on(flag_path, 1);
    // The port's mode is asked of the tool that owns the port, so the panel
    // cannot report a mode the computer cannot see. It used to be derived here
    // from a disk marker and defaulted to "mtp", which went on claiming MTP
    // after storage was taken off the port (the default when no guest runs).
    // podium-usb answers ipod/disk for an exported disk, guest while the
    // guest's own stack owns the port, mtp only when storage is really linked,
    // and none when the port carries the USB network alone.
    char usb_mode[32] = "none";
    const char *margv[] = { g_usb, "mode", NULL };
    if (run_tool(NULL, out, sizeof(out), margv) == 0 && out[0]) {
        out[strcspn(out, "\r\n")] = 0;
        snprintf(usb_mode, sizeof(usb_mode), "%.31s", out);
    }

    dprintf_err(cfd,
                "volume\t%d\nmuted\t%d\nbrightness\t%d\nbrightness_max\t%d\n"
                "audio\t%s\nbt\t%s\nwifi\t%s\nusb_rb\t%s\nusb_mode\t%s\nvnc_mode\t%s\n"
                "upscale\t%d\ngpu\t%d\nram\t%d\nvideo_alt\t%d\n",
                vol, muted, bcur, bmax, route, bt_state, wifi_state,
                rb_fork[0] ? rb_fork : "default", usb_mode,
                vnc_mode[0] ? vnc_mode : "mirror", upscale_on, gpu_on, ram_on,
                video_alt_on);
}

static void handle_volume(int cfd, int ntok, char **tok)
{
    const char *sub = ntok > 1 ? tok[1] : "get";
    char mpath[512], mtxt[16] = "0";
    snprintf(mpath, sizeof(mpath), "%s/muted", g_state);
    read_first_line(mpath, mtxt, sizeof(mtxt));
    int muted = (mtxt[0] == '1');
    int pct = vol_read_pct();

    if (!strcmp(sub, "get")) {
        dprintf_err(cfd, "%d\t%d\n", pct, muted);
        return;
    }
    if (!strcmp(sub, "toggle")) {
        muted = !muted;
        vol_write_pct(pct, muted);
        dprintf_err(cfd, "%d\t%d\n", pct, muted);
        return;
    }
    int val = 0;
    if (!strcmp(sub, "set") && ntok > 2 && parse_int(tok[2], &val))
        pct = iridium_vol_clamp(val);
    else if ((sub[0] == '+' || sub[0] == '-') && parse_int(sub, &val)) {
        long long next = (long long)pct + val;
        if (next < INT_MIN) next = INT_MIN;
        if (next > INT_MAX) next = INT_MAX;
        pct = iridium_vol_clamp((int)next);
    } else {
        dprintf_err(cfd, "error\tinvalid volume command\n");
        return;
    }
    vol_write_pct(pct, 0);
    dprintf_err(cfd, "%d\t0\n", pct);
}

static void handle_brightness(int cfd, int ntok, char **tok)
{
    char bpath[512];
    int cur = 0, maxv = 255;
    if (find_backlight(bpath, sizeof(bpath), &cur, &maxv) != 0) {
        dprintf_err(cfd, "error\tno backlight device\n");
        return;
    }
    const char *sub = ntok > 1 ? tok[1] : "get";
    if (!strcmp(sub, "get")) {
        dprintf_err(cfd, "%d\t%d\n", cur, maxv);
        return;
    }
    int val = 0;
    long long next = cur;
    if (!strcmp(sub, "set") && ntok > 2 && parse_int(tok[2], &val)) next = val;
    else if ((sub[0] == '+' || sub[0] == '-') && parse_int(sub, &val)) next = (long long)cur + val;
    else { dprintf_err(cfd, "error\tinvalid brightness command\n"); return; }

    int minv = maxv >= 10 ? 5 : 1;
    if (next < minv) next = minv;
    if (next > maxv) next = maxv;
    char valbuf[32];
    snprintf(valbuf, sizeof(valbuf), "%d\n", (int)next);
    if (write_text_file(bpath, valbuf) != 0) {
        dprintf_err(cfd, "error\tbacklight write failed\n");
        return;
    }
    dprintf_err(cfd, "%d\t%d\n", (int)next, maxv);
}

static int forward_tool(int cfd, const char *stdin_text, const char *const argv[])
{
    char *out = malloc(65536);
    if (!out) { dprintf_err(cfd, "error\toom\n"); return -1; }
    int rc = run_tool(stdin_text, out, 65536, argv);
    int has_err_prefix = !strncmp(out, "error\t", 6);
    int is_err = (rc != 0) || has_err_prefix;
    if (out[0]) {
        /* Helpers like iridium-rbroot and podium-usb write plain stderr text
         * on non-zero exit; prefix error\t so iridium-ctl reports failure. */
        if (rc != 0 && !has_err_prefix)
            write_all_fd(cfd, "error\t", 6);
        write_all_fd(cfd, out, strlen(out));
    } else if (rc != 0) {
        dprintf_err(cfd, "error\thelper exited with status %d\n", rc);
    } else {
        dprintf_err(cfd, "ok\n");
    }
    free(out);
    return is_err ? -1 : 0;
}

static void dispatch_request(int cfd, char *line)
{
    line[strcspn(line, "\r\n")] = 0;
    if (!line[0]) { dprintf_err(cfd, "error\tempty request\n"); return; }

    char *tok[8] = { 0 };
    int ntok = 0;
    char *p = line;
    while (ntok < 8) {
        tok[ntok++] = p;
        char *tab = strchr(p, '\t');
        if (!tab) break;
        *tab = 0;
        p = tab + 1;
    }
    for (int i = 0; i < ntok; i++) {
        if (!is_safe_arg(tok[i])) {
            dprintf_err(cfd, "error\tinvalid characters in argument\n");
            return;
        }
    }

    const char *v = tok[0];
    if (!strcmp(v, "ping")) {
        dprintf_err(cfd, "ok\n");
    } else if (!strcmp(v, "status")) {
        handle_status(cfd);
    } else if (!strcmp(v, "volume")) {
        handle_volume(cfd, ntok, tok);
    } else if (!strcmp(v, "brightness")) {
        handle_brightness(cfd, ntok, tok);
    } else if (!strcmp(v, "library-sync")) {
        const char *av[] = { g_lib, "sync", NULL };
        forward_tool(cfd, NULL, av);
    } else if (!strcmp(v, "vnc-mode")) {
        if (ntok < 2 || (strcmp(tok[1], "mirror") && strcmp(tok[1], "remote"))) {
            dprintf_err(cfd, "error\tusage: vnc-mode mirror|remote\n");
            return;
        }
        char pbuf[512];
        snprintf(pbuf, sizeof(pbuf), "%s/vnc-mode", g_state);
        char mline[32];
        snprintf(mline, sizeof(mline), "%s\n", tok[1]);
        if (write_text_file(pbuf, mline) != 0)
            dprintf_err(cfd, "error\tfailed to write vnc-mode\n");
        else
            dprintf_err(cfd, "ok\t%s\n", tok[1]);
    } else if (!strcmp(v, "upscale") || !strcmp(v, "gpu") || !strcmp(v, "ram") ||
               !strcmp(v, "video-alt")) {
        if (ntok < 2 || (strcmp(tok[1], "on") && strcmp(tok[1], "off"))) {
            dprintf_err(cfd, "error\tusage: %s on|off\n", v);
            return;
        }
        const char *name = !strcmp(v, "upscale") ? "upscale" :
                           !strcmp(v, "gpu") ? "gpu-presenter" :
                           !strcmp(v, "video-alt") ? "video-alt" : "extra-ram";
        char pbuf[512];
        snprintf(pbuf, sizeof(pbuf), "%s/%s", g_state, name);
        if (write_text_file(pbuf, !strcmp(tok[1], "on") ? "1\n" : "0\n") != 0)
            dprintf_err(cfd, "error\tfailed to write %s\n", name);
        else
            dprintf_err(cfd, "ok\t%s\n", tok[1]);
    } else if (!strcmp(v, "audio") && ntok >= 2) {
        const char *s = tok[1];
        if (!strcmp(s, "route") || !strcmp(s, "wireless-list") ||
            !strcmp(s, "wireless-cached") || !strcmp(s, "wireless-state") ||
            !strcmp(s, "wireless-stop")) {
            const char *av[] = { g_radio, s, NULL };
            forward_tool(cfd, NULL, av);
        } else if (!strcmp(s, "set") && ntok >= 3) {
            const char *r = !strcmp(tok[2], "auto") ? "" : tok[2];
            const char *av[] = { g_radio, "route", r, NULL };
            forward_tool(cfd, NULL, av);
        } else if (!strcmp(s, "wireless-start") && ntok >= 3 && is_ident_arg(tok[2])) {
            const char *av[] = { g_radio, "wireless-start", tok[2], NULL };
            forward_tool(cfd, NULL, av);
        } else {
            dprintf_err(cfd, "error\tdisallowed audio subcommand\n");
        }
    } else if (!strcmp(v, "bt") && ntok >= 2) {
        const char *s = tok[1];
        if (!strcmp(s, "state") || !strcmp(s, "scan") || !strcmp(s, "devices")) {
            char cmd[32];
            snprintf(cmd, sizeof(cmd), "bt-%s", s);
            const char *av[] = { g_radio, cmd, NULL };
            forward_tool(cfd, NULL, av);
        } else if (!strcmp(s, "power") && ntok >= 3 && (!strcmp(tok[2], "on") || !strcmp(tok[2], "off"))) {
            const char *av[] = { g_radio, "bt-power", tok[2], NULL };
            forward_tool(cfd, NULL, av);
        } else if ((!strcmp(s, "connect") || !strcmp(s, "disconnect") || !strcmp(s, "forget")) &&
                   ntok >= 3 && is_bt_addr(tok[2])) {
            char cmd[32];
            snprintf(cmd, sizeof(cmd), "bt-%s", s);
            const char *av[] = { g_radio, cmd, tok[2], NULL };
            forward_tool(cfd, NULL, av);
        } else {
            dprintf_err(cfd, "error\tdisallowed bluetooth subcommand\n");
        }
    } else if (!strcmp(v, "wifi") && ntok >= 2) {
        const char *s = tok[1];
        if (!strcmp(s, "state") || !strcmp(s, "scan") || !strcmp(s, "saved")) {
            char cmd[32];
            snprintf(cmd, sizeof(cmd), "wifi-%s", s);
            const char *av[] = { g_radio, cmd, NULL };
            forward_tool(cfd, NULL, av);
        } else if (!strcmp(s, "power") && ntok >= 3 && (!strcmp(tok[2], "on") || !strcmp(tok[2], "off"))) {
            const char *av[] = { g_radio, "wifi-power", tok[2], NULL };
            forward_tool(cfd, NULL, av);
        } else if (!strcmp(s, "join") && ntok >= 3 && tok[2][0]) {
            const char *psk = ntok >= 4 ? tok[3] : "";
            const char *av[] = { g_radio, "wifi-join", tok[2], NULL };
            forward_tool(cfd, psk, av);
        } else if (!strcmp(s, "forget") && ntok >= 3 && is_ident_arg(tok[2])) {
            const char *av[] = { g_radio, "wifi-forget", tok[2], NULL };
            forward_tool(cfd, NULL, av);
        } else {
            dprintf_err(cfd, "error\tdisallowed wifi subcommand\n");
        }
    } else if (!strcmp(v, "usb") && ntok >= 2) {
        const char *s = tok[1];
        if (!strcmp(s, "mode") && ntok >= 3) {
            const char *m = tok[2];
            if (!strcmp(m, "mtp")) {
                // Storage is an opt-in (podium-usb storage on|off). Choosing
                // MTP has to turn it on as well as detach the disk, or the
                // panel would select MTP and then report `none` from the port.
                char sink[256];
                const char *pm[] = { g_radio, "usb-prefer", "mtp", NULL };
                run_tool(NULL, sink, sizeof(sink), pm);
                const char *son[] = { g_usb, "storage", "on", NULL };
                run_tool(NULL, sink, sizeof(sink), son);
                const char *av[] = { g_usb, "desktop-off", NULL };
                forward_tool(cfd, NULL, av);
            } else if (!strcmp(m, "ipod") || !strcmp(m, "disk")) {
                char sink[256];
                // An explicit iPod or raw-disk choice must not keep an old
                // MTP Sync preference active on the next cable plug-in.
                const char *pg[] = { g_radio, "usb-prefer", "guest", NULL };
                run_tool(NULL, sink, sizeof(sink), pg);
                char dev[256];
                if (get_vpod_drive(dev, sizeof(dev)) != 0) {
                    dprintf_err(cfd, "error\tvPod drive not found\n");
                    return;
                }
                const char *cmd = !strcmp(m, "ipod") ? "desktop-ipod" : "desktop-disk";
                const char *av[] = { g_usb, cmd, "on", dev, NULL };
                forward_tool(cfd, NULL, av);
            } else {
                dprintf_err(cfd, "error\tusage: usb mode mtp|ipod|disk\n");
            }
            return;
        }
        char dev[256];
        if (get_vpod_drive(dev, sizeof(dev)) != 0) {
            dprintf_err(cfd, "error\tvPod drive not found\n");
            return;
        }
        if (!strcmp(s, "list") || !strcmp(s, "active") || !strcmp(s, "restore")) {
            const char *av[] = { g_rbroot, s, dev, NULL };
            forward_tool(cfd, NULL, av);
        } else if (!strcmp(s, "select") && ntok >= 3 && is_ident_arg(tok[2])) {
            const char *av[] = { g_rbroot, "select", dev, tok[2], NULL };
            if (forward_tool(cfd, NULL, av) == 0) {
                /* Match iridium-rbroot normalization (.rockbox-X -> X, .rockbox -> default). */
                const char *norm = !strncasecmp(tok[2], ".rockbox-", 9) ? tok[2] + 9 : tok[2];
                if (!norm[0] || !strcasecmp(norm, "default") || !strcasecmp(norm, ".rockbox"))
                    norm = "default";
                char rpath[512], fl[128];
                snprintf(rpath, sizeof(rpath), "%s/rb-usb-fork", g_state);
                snprintf(fl, sizeof(fl), "%s\n", norm);
                write_text_file(rpath, fl);
            }
        } else {
            dprintf_err(cfd, "error\tdisallowed usb subcommand\n");
        }
    } else if (!strcmp(v, "yt") && ntok >= 2) {
        const char *s = tok[1];
        if (!strcmp(s, "auth-state") || !strcmp(s, "auth-begin") ||
            !strcmp(s, "auth-poll") || !strcmp(s, "auth-logout") ||
            !strcmp(s, "playlists")) {
            const char *av[] = { g_yt, s, NULL };
            forward_tool(cfd, NULL, av);
        } else if ((!strcmp(s, "search") || !strcmp(s, "playlist")) && ntok >= 3 && tok[2][0]) {
            const char *av[] = { g_yt, s, tok[2], NULL };
            forward_tool(cfd, NULL, av);
        } else if (!strcmp(s, "download") && ntok >= 3 && is_ident_arg(tok[2])) {
            const char *title = ntok >= 4 ? tok[3] : tok[2];
            const char *artist = ntok >= 5 ? tok[4] : "";
            const char *album = ntok >= 6 ? tok[5] : "";
            const char *av[] = { g_yt, "download", tok[2], title, artist, album, NULL };
            forward_tool(cfd, NULL, av);
        } else {
            dprintf_err(cfd, "error\tdisallowed yt subcommand\n");
        }
    } else {
        dprintf_err(cfd, "error\tunknown or disallowed verb\n");
    }
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--socket") && i + 1 < argc) g_sock = argv[++i];
        else if (!strcmp(argv[i], "--radio-ctl") && i + 1 < argc) g_radio = argv[++i];
        else if (!strcmp(argv[i], "--yt-ctl") && i + 1 < argc) g_yt = argv[++i];
        else if (!strcmp(argv[i], "--lib-ctl") && i + 1 < argc) g_lib = argv[++i];
        else if (!strcmp(argv[i], "--rbroot") && i + 1 < argc) g_rbroot = argv[++i];
        else if (!strcmp(argv[i], "--drive") && i + 1 < argc) g_drive = argv[++i];
        else if (!strcmp(argv[i], "--usb-ctl") && i + 1 < argc) g_usb = argv[++i];
        else if (!strcmp(argv[i], "--backlight") && i + 1 < argc) g_backlight = argv[++i];
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) g_state = argv[++i];
        else {
            fprintf(stderr, "usage: %s [--socket PATH] ...\n", argv[0]);
            return 2;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    char dir[512];
    snprintf(dir, sizeof(dir), "%s", g_sock);
    char *sl = strrchr(dir, '/');
    if (sl && sl != dir) { *sl = 0; mkdir(dir, 0755); }
    unlink(g_sock);

    int lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (lfd < 0) { perror("iridium-ctld: socket"); return 1; }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(g_sock) >= sizeof(addr.sun_path)) {
        fprintf(stderr, "iridium-ctld: socket path too long\n");
        close(lfd);
        return 1;
    }
    strcpy(addr.sun_path, g_sock);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 16) != 0) {
        perror("iridium-ctld: bind/listen");
        close(lfd);
        return 1;
    }
    /* Allow gid 100 (desktop user "iridium") to access the control socket. */
    if (chown(g_sock, 0, USERS_GID) != 0) { /* non-root test run ignores */ }
    chmod(g_sock, 0660);

    while (!stop_req) {
        struct pollfd pfd = { .fd = lfd, .events = POLLIN };
        int pr = poll(&pfd, 1, -1);
        if (pr < 0) { if (errno == EINTR) continue; break; }
        int cfd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd < 0) { if (errno == EINTR) continue; continue; }

        char req[4096];
        size_t len = 0;
        while (len + 1 < sizeof(req)) {
            ssize_t r = read(cfd, req + len, sizeof(req) - 1 - len);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            len += (size_t)r;
            if (memchr(req, '\n', len)) break;
        }
        req[len] = 0;
        dispatch_request(cfd, req);
        close(cfd);
    }

    close(lfd);
    unlink(g_sock);
    return 0;
}
