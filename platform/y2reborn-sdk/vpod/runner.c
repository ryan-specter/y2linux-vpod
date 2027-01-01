/* The vPod Classic engine as a child process of the Reborn app: stdin carries
 * the shared key bytes, stdout carries PCM (AUDIO_OUT=-), frames and events
 * arrive on the frames FIFO as IPF1/IPE1 messages (docs/PLATFORMS.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "vpod.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define FRAME_MAGIC 0x31465049u /* "IPF1" */
#define EVENT_MAGIC 0x31455049u /* "IPE1" */
#define HEADER_BYTES 16u
#define MAX_PAYLOAD (1024u * 768u * 2u)

struct vpod_runner {
    pid_t pid;
    int in_fd, out_fd, fifo_fd;
    char fifo_path[512];
    bool alive;
    int exit_status;
    vpod_frame_fn on_frame;
    vpod_event_fn on_event;
    void *user;
    uint8_t header[HEADER_BYTES];
    size_t header_used;
    uint8_t *payload;
    size_t payload_cap, payload_used, payload_need;
    uint16_t frame_w, frame_h;
    uint32_t frame_seq;
    bool in_frame;
};

uint32_t vpod_rgb565_to_rgb32(uint16_t v) {
    uint32_t r = (v >> 11) & 31u, g = (v >> 5) & 63u, b = v & 31u;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void close_fds(vpod_runner *r) {
    if (r->in_fd >= 0) { close(r->in_fd); r->in_fd = -1; }
    if (r->out_fd >= 0) { close(r->out_fd); r->out_fd = -1; }
    if (r->fifo_fd >= 0) { close(r->fifo_fd); r->fifo_fd = -1; }
}

vpod_runner *runner_start(const vpod_env *env, vpod_frame_fn on_frame, vpod_event_fn on_event, void *user) {
    vpod_runner *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->pid = -1;
    r->in_fd = r->out_fd = r->fifo_fd = -1;
    r->on_frame = on_frame;
    r->on_event = on_event;
    r->user = user;

    char run_dir[640];
    snprintf(run_dir, sizeof run_dir, "%s/run", env->state_dir);
    vpod_rm_rf(run_dir);
    if (!vpod_mkdirs(run_dir)) { free(r); return NULL; }
    char tmp_env[680];
    snprintf(tmp_env, sizeof tmp_env, "%s/", run_dir);
    snprintf(r->fifo_path, sizeof r->fifo_path, "%s/frames.fifo", run_dir);
    unlink(r->fifo_path);
    char power_path[680];
    snprintf(power_path, sizeof power_path, "%s/power.json", run_dir);
    static const char power[] = "{\"battery\":{\"has_battery\":false}}\n";
    vpod_write_file(power_path, power, sizeof power - 1);
    char log_path[680];
    snprintf(log_path, sizeof log_path, "%s/runner.log", run_dir);

    int in_pipe[2], out_pipe[2];
    if (pipe(in_pipe) != 0) { free(r); return NULL; }
    if (pipe(out_pipe) != 0) { close(in_pipe[0]); close(in_pipe[1]); free(r); return NULL; }
    pid_t pid = fork();
    if (pid < 0) {
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        free(r);
        return NULL;
    }
    if (pid == 0) {
        dup2(in_pipe[0], STDIN_FILENO);
        dup2(out_pipe[1], STDOUT_FILENO);
        int log = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (log >= 0) { dup2(log, STDERR_FILENO); if (log > 2) close(log); }
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        const char *mode = getenv("VPOD_EMU_MODE");
        bool accurate = mode && !strcmp(mode, "accurate");
        setenv("VPOD_MACHINE", "classic", 1);
        setenv("VPOD_EMU_MODE", accurate ? "accurate" : "performance", 1);
        setenv("VPOD_CLASSIC_RAM_MB", accurate ? "64" : "96", 1);
        setenv("RUNNER_TMP", tmp_env, 1);
        setenv("FRAMES_FIFO", r->fifo_path, 1);
        setenv("AUDIO_OUT", "-", 1);
        setenv("VDISK", env->drive_dir, 1);
        setenv("HIBERNATE_ON_EOF", "1", 1);
        setenv("PODIUM_POWER_JSON", power_path, 1);
        setenv("VPOD_ROOT", env->app_dir, 1);
        setenv("VPOD_DATA_DIR", env->data_dir, 1);
        execl(env->runner_path, env->runner_path, env->body_path, (char *)NULL);
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    r->pid = pid;
    r->in_fd = in_pipe[1];
    r->out_fd = out_pipe[0];
    int fl = fcntl(r->out_fd, F_GETFL, 0);
    if (fl >= 0) fcntl(r->out_fd, F_SETFL, fl | O_NONBLOCK);
    r->alive = true;
    return r;
}

bool runner_alive(vpod_runner *r) { return r && r->alive; }
int runner_exit_status(vpod_runner *r) { return r ? r->exit_status : -1; }

static void reap(vpod_runner *r) {
    if (!r->alive || r->pid <= 0) return;
    int st = 0;
    pid_t got = waitpid(r->pid, &st, WNOHANG);
    if (got == r->pid) {
        r->alive = false;
        r->exit_status = st;
        close_fds(r);
    }
}

static void handle_message(vpod_runner *r) {
    uint32_t magic = le32(r->header);
    if (magic == EVENT_MAGIC) {
        uint16_t kind = le16(r->header + 4);
        uint32_t value = le32(r->header + 8);
        if (r->on_event) r->on_event(r->user, kind, value);
        r->header_used = 0;
        return;
    }
    if (magic != FRAME_MAGIC) {
        r->header_used = 0;
        return;
    }
    uint16_t w = le16(r->header + 4), h = le16(r->header + 6);
    uint32_t seq = le32(r->header + 8);
    size_t need = (size_t)w * h * 2u;
    if (!w || !h || need > MAX_PAYLOAD) { r->header_used = 0; return; }
    if (r->payload_cap < need) {
        uint8_t *grown = realloc(r->payload, need);
        if (!grown) { r->header_used = 0; return; }
        r->payload = grown;
        r->payload_cap = need;
    }
    r->frame_w = w;
    r->frame_h = h;
    r->frame_seq = seq;
    r->payload_need = need;
    r->payload_used = 0;
    r->in_frame = true;
    r->header_used = 0;
}

void runner_poll(vpod_runner *r) {
    if (!r) return;
    reap(r);
    if (r->fifo_fd < 0 && access(r->fifo_path, F_OK) == 0) {
        r->fifo_fd = open(r->fifo_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (r->fifo_fd >= 0) r->header_used = 0;
    }
    if (r->fifo_fd < 0) return;
    for (;;) {
        ssize_t n;
        if (!r->in_frame) {
            n = read(r->fifo_fd, r->header + r->header_used, HEADER_BYTES - r->header_used);
            if (n > 0) {
                r->header_used += (size_t)n;
                if (r->header_used == HEADER_BYTES) handle_message(r);
                continue;
            }
        } else {
            n = read(r->fifo_fd, r->payload + r->payload_used, r->payload_need - r->payload_used);
            if (n > 0) {
                r->payload_used += (size_t)n;
                if (r->payload_used == r->payload_need) {
                    r->in_frame = false;
                    if (r->on_frame) r->on_frame(r->user, r->payload, r->frame_w, r->frame_h, r->frame_seq);
                }
                continue;
            }
        }
        if (n < 0 && errno == EINTR) continue;
        break;
    }
}

int runner_audio_read(vpod_runner *r, int16_t *samples, int max_samples) {
    if (!r || r->out_fd < 0 || max_samples <= 0) return 0;
    ssize_t n = read(r->out_fd, samples, (size_t)max_samples * 2u);
    if (n <= 0) return 0;
    return (int)(n / 2);
}

bool runner_send(vpod_runner *r, const char *bytes, size_t n) {
    if (!r || r->in_fd < 0 || !r->alive) return false;
    size_t sent = 0;
    while (sent < n) {
        ssize_t w = write(r->in_fd, bytes + sent, n - sent);
        if (w < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        sent += (size_t)w;
    }
    return true;
}

void runner_stop(vpod_runner *r) {
    if (!r) return;
    if (r->alive && r->pid > 0) {
        if (r->in_fd >= 0) { close(r->in_fd); r->in_fd = -1; }
        int st = 0;
        for (int i = 0; i < 200; i++) {
            pid_t got = waitpid(r->pid, &st, WNOHANG);
            if (got == r->pid) { r->alive = false; r->exit_status = st; break; }
            usleep(10 * 1000);
        }
        if (r->alive) {
            kill(r->pid, SIGTERM);
            for (int i = 0; i < 100; i++) {
                pid_t got = waitpid(r->pid, &st, WNOHANG);
                if (got == r->pid) { r->alive = false; r->exit_status = st; break; }
                usleep(10 * 1000);
            }
        }
        if (r->alive) {
            kill(r->pid, SIGKILL);
            waitpid(r->pid, &st, 0);
            r->alive = false;
            r->exit_status = st;
        }
    }
    close_fds(r);
    unlink(r->fifo_path);
}

void runner_free(vpod_runner *r) {
    if (!r) return;
    runner_stop(r);
    free(r->payload);
    free(r);
}
