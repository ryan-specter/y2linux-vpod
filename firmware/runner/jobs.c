/* Programs that work for the guest while the guest runs on: see jobs.h. */
#define _GNU_SOURCE
#include "jobs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#include <sys/prctl.h>
#endif

#include "fd_cloexec.h"

#define JOBS 4              /* a Wi-Fi scan can run beside a download */
#define JOB_TEXT 8192       /* a program's own lines: what a guest's reply holds */
#define JOB_READS 64        /* reads of 4 KB in one look: a chatty program cannot hold the guest */
#define JOB_STOP_MS 300     /* how long a stopped program has to tidy up */

extern char **environ;

struct job {
    int id;                 /* the number the guest knows; 0: a free place */
    pid_t pid;              /* the program and its process group; 0 once it has ended */
    int out;                /* the end of its output that we read */
    const char *failed;     /* why it failed when it does not say so itself */
    char line[512];         /* the line of output still being read */
    size_t line_len;
    char text[JOB_TEXT];    /* its own lines, without those about progress */
    size_t text_len;
    long long heard_ms;     /* when it last said something */
    int quiet_ms;
    int percent;            /* progress as the guest gets it; -1: not known */
    long long done, total, speed;
    char doing[96];
    long long mark_ms, mark_done;   /* where the current speed sample started */
    char folder[128];       /* where it leaves a file, or "" */
    char name[256];         /* the file it left there */
    int file;               /* ... open for the guest, or -1 */
};
static struct job jobs[JOBS];

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* The folder that holds one folder for each job that makes a file. */
static const char *incoming(void)
{
    const char *dir = getenv("VPOD_INCOMING");
    return dir && *dir ? dir : "/data/iridium/incoming";
}

/* Remove a job's folder and the files in it. A job makes no folders of its
 * own, so this never goes deeper. */
static void remove_folder(const char *folder)
{
    char path[512];
    struct dirent *e;
    DIR *d = opendir(folder);

    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        unlink(path);
    }
    closedir(d);
    rmdir(folder);
}

static struct job *job_find(int id)
{
    for (int i = 0; i < JOBS; i++)
        if (id > 0 && jobs[i].id == id) return &jobs[i];
    return NULL;
}

/* A runner that was ended in the middle of a job leaves its folder behind. */
static void remove_old_folders(void)
{
    char path[512];
    struct dirent *e;
    DIR *d = opendir(incoming());

    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        int id = atoi(e->d_name);
        if (id <= 0 || job_find(id)) continue;
        snprintf(path, sizeof path, "%s/%s", incoming(), e->d_name);
        remove_folder(path);
    }
    closedir(d);
}

/* End the program and everything it started, and wait until it is gone. */
static void job_kill(struct job *j)
{
    int gone = 0;

    kill(-j->pid, SIGTERM);
    for (int ms = 0; ms < JOB_STOP_MS && !gone; ms += 10) {
        gone = waitpid(j->pid, NULL, WNOHANG) == j->pid;
        if (!gone) usleep(10000);
    }
    kill(-j->pid, SIGKILL);     /* helpers it left running, or itself */
    while (!gone && waitpid(j->pid, NULL, 0) < 0 && errno == EINTR) {}
    j->pid = 0;
    close(j->out);
    j->out = -1;
}

/* Forget a job and remove what it made. */
static void job_free(struct job *j)
{
    if (j->pid) job_kill(j);
    if (j->file >= 0) close(j->file);
    if (j->folder[0]) remove_folder(j->folder);
    memset(j, 0, sizeof *j);
}

/* A place for a new job: a free one, else that of the oldest finished job. */
static struct job *job_place(void)
{
    struct job *old = NULL;

    for (int i = 0; i < JOBS; i++) {
        if (!jobs[i].id) return &jobs[i];
        if (!jobs[i].pid && (!old || jobs[i].id < old->id)) old = &jobs[i];
    }
    if (old) job_free(old);
    return old;
}

/* In the child: an ordinary program again. It must not run at the guest's
 * priority or on the guest's core, and it must not outlive the runner. */
static void child_setup(int out, int in)
{
    setpgid(0, 0);
    signal(SIGPIPE, SIG_DFL);
#ifdef __linux__
    cpu_set_t all;
    memset(&all, 0xff, sizeof all);
    sched_setaffinity(0, sizeof all, &all);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
#endif
    setpriority(PRIO_PROCESS, 0, 5);
    if (in < 0) in = open("/dev/null", O_RDONLY);
    cloexec_from(3);
    dup2(in, 0);
    dup2(out, 1);
}

int job_start(const struct job_spec *spec, const char **why)
{
    static int last;
    struct job *j;
    int out[2], in[2] = { -1, -1 };
    size_t n = 0;
    char **env, var[256];
    pid_t pid;

    *why = "This is not part of this build.";
    if (access(spec->tool, X_OK) != 0) return 0;
    *why = "Your Y2 is still busy. Try again in a moment.";
    if (!(j = job_place())) return 0;
    *why = "Your Y2 is out of memory. Restart it and try again.";

    memset(j, 0, sizeof *j);
    j->file = -1;
    /* Not from 1 again after a restart: a guest that was put to sleep with a
     * job open must not find another one under its number. */
    if (!last) last = (int)(time(NULL) & 0x3ffffff);
    last++;
    if (spec->folder_env) {
        remove_old_folders();
        snprintf(j->folder, sizeof j->folder, "%s/%d", incoming(), last);
        mkdir(incoming(), 0700);
        if (mkdir(j->folder, 0700) != 0) {
            *why = "Your Y2 is out of space.";
            j->folder[0] = 0;
            return 0;
        }
    }

    /* The environment is made here: after fork() only plain system calls are
     * safe, because another thread may have held a lock of the C library. */
    while (environ[n]) n++;
    env = malloc((n + 2) * sizeof *env);
    if (!env || pipe(out) != 0) {
        free(env);
        job_free(j);
        return 0;
    }
    if (spec->input && pipe(in) != 0) {
        free(env);
        close(out[0]);
        close(out[1]);
        job_free(j);
        return 0;
    }
    memcpy(env, environ, n * sizeof *env);
    if (spec->folder_env) {
        snprintf(var, sizeof var, "%s=%s", spec->folder_env, j->folder);
        env[n++] = var;
    }
    env[n] = NULL;

    pid = fork();
    if (pid == 0) {
        child_setup(out[1], in[0]);
        execve(spec->tool, spec->argv, env);
        _exit(127);
    }
    free(env);
    close(out[1]);
    if (in[0] >= 0) close(in[0]);
    if (pid < 0) {
        close(out[0]);
        if (in[1] >= 0) close(in[1]);
        job_free(j);
        return 0;
    }
    setpgid(pid, pid);          /* here too: job_stop() may come before the child ran */
    if (in[1] >= 0) {
        /* Shorter than a pipe holds, so this cannot wait for the program. It
         * never appears in the list of processes. */
        char line[1100];
        int len = snprintf(line, sizeof line, "%s\n", spec->input);
        (void)!write(in[1], line, (size_t)len);
        memset(line, 0, sizeof line);
        close(in[1]);
    }
    fcntl(out[0], F_SETFL, O_NONBLOCK);
    fcntl(out[0], F_SETFD, FD_CLOEXEC);
    j->id = last;
    j->pid = pid;
    j->out = out[0];
    j->quiet_ms = spec->quiet_ms;
    j->heard_ms = now_ms();
    j->percent = -1;
    j->done = j->total = j->speed = -1;
    *why = NULL;
    return j->id;
}

/* Take the line that has been read: progress, or one of the program's own. */
static void job_line(struct job *j, long long now)
{
    long long done, total;
    int percent, at = 0;

    j->line[j->line_len] = 0;
    if (sscanf(j->line, "@download %lld %lld %n", &done, &total, &at) == 2 && at) {
        if (!j->mark_ms || done < j->mark_done) {   /* a new file */
            j->mark_ms = now;
            j->mark_done = done;
            j->speed = -1;
        } else if (now - j->mark_ms >= 1000) {
            long long s = (done - j->mark_done) * 1000 / (now - j->mark_ms);
            j->speed = j->speed >= 0 ? (j->speed * 7 + s * 3) / 10 : s;
            j->mark_ms = now;
            j->mark_done = done;
        }
        j->done = done;
        j->total = total > 0 ? total : -1;
        j->percent = total > 0 ? (int)(done >= total ? 100 : done * 100 / total) : -1;
        snprintf(j->doing, sizeof j->doing, "%.90s", j->line + at);
    } else if (sscanf(j->line, "@progress %d %n", &percent, &at) == 1) {
        j->percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
        j->done = j->total = j->speed = -1;
        j->mark_ms = 0;
        if (at) snprintf(j->doing, sizeof j->doing, "%.90s", j->line + at);
    } else if (j->line[0] != '@' && j->line_len && j->text_len + j->line_len + 2 <= sizeof j->text) {
        memcpy(j->text + j->text_len, j->line, j->line_len);
        j->text_len += j->line_len;
        j->text[j->text_len++] = '\n';
        j->text[j->text_len] = 0;
    }
    for (char *p = j->doing; *p; p++)
        if (*p == '\t') *p = ' ';       /* the guest splits its answer at tabs */
}

/* The program says "ok <tab> PATH". Give the guest the name and the size, and
 * keep the file only when it really is in the job's own folder. */
static void job_made(struct job *j)
{
    struct stat st;
    char path[512], *p = strstr(j->text, "ok\t");
    size_t n = strlen(j->folder);

    if (!p || (p != j->text && p[-1] != '\n')) return;
    p += 3;
    p[strcspn(p, "\t\n")] = 0;
    if (strncmp(p, j->folder, n) == 0 && p[n] == '/' && !strchr(p + n + 1, '/')) {
        snprintf(j->name, sizeof j->name, "%s", p + n + 1);
        snprintf(path, sizeof path, "%s/%s", j->folder, j->name);
        j->file = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    }
    if (j->file < 0 || fstat(j->file, &st) != 0 || !S_ISREG(st.st_mode)) {
        j->failed = "The file was damaged on the way. Try again.";
        j->text[0] = 0;
        return;
    }
    snprintf(j->text, sizeof j->text, "ok\t%s\t%lld\n", j->name, (long long)st.st_size);
}

/* Read what the program has said, and notice when it has ended. */
static void job_poll(struct job *j)
{
    char buf[4096];
    long long now = now_ms();
    int status = 0, ended;

    if (!j->pid) return;
    /* Asked before the last read, so nothing it said at the end is missed. */
    ended = waitpid(j->pid, &status, WNOHANG) == j->pid;
    for (int i = 0; i < JOB_READS; i++) {
        ssize_t n = read(j->out, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        j->heard_ms = now;
        for (ssize_t k = 0; k < n; k++) {
            if (buf[k] == '\n') {
                job_line(j, now);
                j->line_len = 0;
            } else if (j->line_len + 1 < sizeof j->line) {
                j->line[j->line_len++] = buf[k];
            }
        }
    }
    if (!ended) {
        if (now - j->heard_ms < j->quiet_ms) return;
        job_kill(j);
        j->failed = "That took too long. Try again.";
        return;
    }
    if (j->line_len) job_line(j, now);
    j->pid = 0;
    close(j->out);
    j->out = -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        j->failed = "That did not work. Try again.";
    else if (j->folder[0])
        job_made(j);
}

/* Whether the program gave a reason itself. */
static int job_has_reason(const struct job *j)
{
    return strncmp(j->text, "error\t", 6) == 0 || strstr(j->text, "\nerror\t") != NULL;
}

void job_look(int id, char *out, size_t cap)
{
    struct job *j = job_find(id);
    long long left = -1;

    if (!j) {
        snprintf(out, cap, "error\tThat was stopped.\n");
        return;
    }
    job_poll(j);
    if (j->pid) {
        if (j->speed > 0 && j->total > j->done)
            left = (j->total - j->done + j->speed - 1) / j->speed;
        snprintf(out, cap, "run\t%d\t%lld\t%lld\t%lld\t%lld\t%s\n",
                 j->percent, j->done, j->total, j->speed, left, j->doing);
    } else if (j->failed && !job_has_reason(j)) {
        snprintf(out, cap, "error\t%s\n", j->failed);
    } else {
        snprintf(out, cap, "%s", j->text[0] ? j->text : "ok\n");
    }
}

void job_stop(int id)
{
    struct job *j = job_find(id);

    if (j) job_free(j);
}

long job_read(int id, unsigned long offset, void *buf, size_t len)
{
    struct job *j = job_find(id);

    if (!j || j->pid || j->file < 0) return -1;
    return (long)pread(j->file, buf, len, (off_t)offset);
}
