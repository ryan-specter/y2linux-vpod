/* Host reproduction of the microSD confirm hang. Includes the real conduit. */
#define main conduit_main
#include "podium-conduit.c"
#undef main

#include <sys/time.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>
#include <assert.h>

static int wrfd = -1;

static void send_key(int code, int value, long sec_delta)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    gettimeofday(&e.time, NULL);
    e.time.tv_sec += sec_delta;
    e.type = EV_KEY;
    e.code = (unsigned short)code;
    e.value = value;
    if (write(wrfd, &e, sizeof e) != (ssize_t)sizeof e)
        perror("write key");
}

static void tap(int delay_ms, long sec_delta)
{
    usleep((useconds_t)delay_ms * 1000);
    send_key(KEY_ENTER, 1, sec_delta);
    usleep(20000);
    send_key(KEY_ENTER, 0, sec_delta);
}

static void on_alarm(int sig)
{
    (void)sig;
    const char *s = "TIMEOUT page_wait still waiting\n";
    write(2, s, strlen(s));
    _exit(99);
}

static void stamp_open(struct inputs *in)
{
#ifdef OPENED_WALL
    struct timeval tv;
    gettimeofday(&tv, NULL);
    in->opened_us = (long long)tv.tv_sec * 1000000 + tv.tv_usec;
#else
    in->opened_ms = now_ms();
#endif
    key_press_reset();
}

static int run_confirm(struct panel *p, struct inputs *in, int n_hints, int delay_ms, long sec_delta, int taps, int wait_ms)
{
    if (n_hints == 1) {
        static const struct ui_hint ok[] = {{UG_OK, "OK"}};
        message_render_hints(p, IR_SYM_DONE, "microSD Card", "Your card is ready.", ok, 1);
    } else {
        static const struct ui_hint two[] = {{UG_OK, "Start RepriseOS"}, {UG_BACK, "Iridium Menu"}};
        message_render_hints(p, IR_SYM_DONE, "iPod", "You're all set\n\nRepriseOS is ready.", two, 2);
    }
    pid_t pid = fork();
    if (pid == 0) {
        tap(delay_ms, sec_delta);
        if (taps > 1)
            tap(400, sec_delta);
        _exit(0);
    }
    signal(SIGALRM, on_alarm);
    alarm((unsigned)((wait_ms + 999) / 1000));
    int key = page_wait(in);
    alarm(0);
    waitpid(pid, NULL, 0);
    return key;
}

int main(int argc, char **argv)
{
    const char *tag = argc > 1 ? argv[1] : "tree";
    const char *which = argc > 2 ? argv[2] : "all";
    int pfd[2];
    if (pipe(pfd) != 0)
        return 2;
    wrfd = pfd[1];
    fcntl(pfd[0], F_SETFL, O_NONBLOCK);

    struct panel p;
    memset(&p, 0, sizeof p);
    p.fd = -1;
    p.width = 480;
    p.height = 360;
    p.bpp = 32;
    p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    if (!p.mem || ui_open(&p) < 0)
        return 3;

    struct inputs in;
    memset(&in, 0, sizeof in);
    in.fd[0] = pfd[0];
    in.count = 1;
    snprintf(in.name[0], sizeof in.name[0], "gpio-keys");

    if (!strcmp(which, "all") || !strcmp(which, "delayed-now")) {
        stamp_open(&in);
        printf("CASE %s delayed-now-stamp n=1\n", tag);
        fflush(stdout);
        int k = run_confirm(&p, &in, 1, 600, 0, 1, 2000);
        printf("RESULT %s delayed-now key=%d\n", tag, k);
        fflush(stdout);
    }
    if (!strcmp(which, "all") || !strcmp(which, "delayed-past")) {
        stamp_open(&in);
        printf("CASE %s delayed-past-stamp n=1 one tap\n", tag);
        fflush(stdout);
        int k = run_confirm(&p, &in, 1, 600, -7200, 1, 2000);
        printf("RESULT %s delayed-past key=%d\n", tag, k);
        fflush(stdout);
    }
    if (!strcmp(which, "all") || !strcmp(which, "two-tap-past")) {
        stamp_open(&in);
        printf("CASE %s delayed-past-stamp n=1 two taps\n", tag);
        fflush(stdout);
        int k = run_confirm(&p, &in, 1, 600, -7200, 2, 2500);
        printf("RESULT %s two-tap-past key=%d\n", tag, k);
        fflush(stdout);
    }
    if (!strcmp(which, "all") || !strcmp(which, "start-now")) {
        stamp_open(&in);
        printf("CASE %s delayed-now-stamp n=2 Start firmware\n", tag);
        fflush(stdout);
        int k = run_confirm(&p, &in, 2, 600, 0, 1, 2000);
        printf("RESULT %s start-firmware key=%d\n", tag, k);
        fflush(stdout);
    }
    if (!strcmp(which, "all") || !strcmp(which, "start-past")) {
        stamp_open(&in);
        printf("CASE %s delayed-past-stamp n=2 Start firmware one tap\n", tag);
        fflush(stdout);
        int k = run_confirm(&p, &in, 2, 600, -7200, 1, 2000);
        printf("RESULT %s start-past key=%d\n", tag, k);
        fflush(stdout);
    }
    return 0;
}
