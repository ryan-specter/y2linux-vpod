/*
 * iridium-pointer: the click wheel as a mouse for the Iridium desktop.
 *
 * The Y2 has no touch screen and no USB host port, so the desktop's only
 * local input is the wheel and its five buttons. This program reads them
 * and drives a virtual mouse through uinput, which the desktop's X server
 * opens like any other evdev mouse:
 *
 *   wheel            moves the pointer up and down (faster turns go further)
 *   Left / Right     move it sideways; holding them speeds up
 *   Center           left button (hold it and turn the wheel to drag)
 *   Play             right button (menus)
 *   Menu, short      switches the wheel between pointing and scrolling
 *   Menu, 2 s hold   leaves the desktop (the program exits with status 0)
 *
 * Nothing else reads the buttons while the desktop runs (the menu and the
 * guest are stopped), so the devices are grabbed to keep stray consumers out.
 *
 * Usage: iridium-pointer [--name NAME]
 * On start it prints the virtual device's event node (e.g. /dev/input/event6)
 * on stdout and closes stdout, so the launcher can point X at it.
 * Exit: 0 after a Menu hold or SIGTERM, 1 on a setup error.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "iridium-click.h"

#define MAX_INPUTS   16
#define HOLD_MS      2000   /* Menu hold that leaves, as everywhere in Iridium */
#define TICK_MS      16     /* sideways movement and hold checks run at ~60 Hz */
#define BIT(a, n)    ((a)[(n) / 8] & (1u << ((n) % 8)))

static volatile sig_atomic_t g_stop;

/* SIGTERM/SIGINT: leave the loop and remove the virtual device. */
static void on_signal(int sig) { (void)sig; g_stop = 1; }

/* Monotonic milliseconds. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Send one event to the virtual device. */
static void emit(int fd, int type, int code, int value)
{
    struct input_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = (unsigned short)type;
    ev.code = (unsigned short)code;
    ev.value = value;
    if (write(fd, &ev, sizeof ev) < 0) { /* the X server reads it or it is lost */ }
}

/* End one batch of events. */
static void syn(int fd) { emit(fd, EV_SYN, SYN_REPORT, 0); }

/* Open every input device that has the Y2's navigation keys or the wheel's
 * up/down keys; returns how many were opened. */
static int open_inputs(int *fds)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while ((e = readdir(d)) && n < MAX_INPUTS) {
        char path[300];
        unsigned char keys[KEY_MAX / 8 + 1];
        if (strncmp(e->d_name, "event", 5)) continue;
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        memset(keys, 0, sizeof keys);
        char name[128] = "";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (strstr(name, "Iridium") || ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0 ||
            !(BIT(keys, KEY_ENTER) || BIT(keys, KEY_UP) || BIT(keys, KEY_PLAYPAUSE))) {
            close(fd);
            continue;
        }
        ioctl(fd, EVIOCGRAB, 1);
        fds[n++] = fd;
    }
    closedir(d);
    return n;
}

/* Create the virtual mouse; returns its fd and writes its event node into
 * node (empty when sysfs does not name it). */
static int make_mouse(const char *name, char *node, size_t len)
{
    struct uinput_setup us;
    char sys[64] = "";
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_RELBIT, REL_X);
    ioctl(fd, UI_SET_RELBIT, REL_Y);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
    ioctl(fd, UI_SET_RELBIT, REL_HWHEEL);
    memset(&us, 0, sizeof us);
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1d6b;          /* the Linux Foundation's id, as uinput devices use */
    us.id.product = 0x0104;
    snprintf(us.name, sizeof us.name, "%s", name);
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    node[0] = 0;
    if (ioctl(fd, UI_GET_SYSNAME(sizeof sys), sys) >= 0) {
        /* /sys/devices/virtual/input/inputN/eventM names the node. */
        char dir[128];
        snprintf(dir, sizeof dir, "/sys/devices/virtual/input/%s", sys);
        for (int tries = 0; tries < 50 && !node[0]; tries++) {
            DIR *d = opendir(dir);
            struct dirent *e;
            while (d && (e = readdir(d)))
                if (!strncmp(e->d_name, "event", 5)) snprintf(node, len, "/dev/input/%s", e->d_name);
            if (d) closedir(d);
            if (!node[0]) usleep(20000);
        }
    }
    return fd;
}

/* The pointer's state between events. */
struct state {
    int scroll;                 /* 1: the wheel scrolls instead of pointing */
    long long last_detent;      /* when the wheel last moved (acceleration) */
    int streak;                 /* detents in quick succession */
    int left_down, right_down;  /* sideways keys held */
    long long side_since;       /* when the sideways hold began */
    long long menu_since;       /* Menu down time, 0 when up */
    int menu_used;              /* another key went with this Menu press */
};

/* A wheel detent: dir -1 (up) or +1 (down); big is a fast-turn page key. */
static void detent(int ufd, struct state *s, int dir, int big)
{
    long long t = now_ms();
    click();                    /* the wheel's click, as everywhere in Iridium */
    s->streak = (t - s->last_detent < 70) ? s->streak + 1 : 0;
    s->last_detent = t;
    if (s->scroll) {
        emit(ufd, EV_REL, REL_WHEEL, -dir * (big ? 3 : 1));
    } else {
        int step = 4 + s->streak * 3;
        if (step > 28) step = 28;
        if (big) step *= 3;
        emit(ufd, EV_REL, REL_Y, dir * step);
    }
    syn(ufd);
}

/* Handle one key event from the Y2; returns 1 when the desktop should end. */
static int key(int ufd, struct state *s, const struct input_event *ev)
{
    int down = ev->value != 0, press = ev->value == 1;
    if (press && ev->code != KEY_UP && ev->code != KEY_DOWN && ev->code != KEY_PAGEUP &&
        ev->code != KEY_PAGEDOWN && ev->code != KEY_POWER)
        click();
    if (ev->code != KEY_BACK && press) s->menu_used = 1;
    switch (ev->code) {
    case KEY_UP: case KEY_DOWN:
        if (press || ev->value == 2) detent(ufd, s, ev->code == KEY_UP ? -1 : 1, 0);
        break;
    case KEY_PAGEUP: case KEY_PAGEDOWN:
        if (press || ev->value == 2) detent(ufd, s, ev->code == KEY_PAGEUP ? -1 : 1, 1);
        break;
    case KEY_ENTER:
        if (ev->value != 2) { emit(ufd, EV_KEY, BTN_LEFT, down); syn(ufd); }
        break;
    case KEY_PLAYPAUSE:
        if (ev->value != 2) { emit(ufd, EV_KEY, BTN_RIGHT, down); syn(ufd); }
        break;
    case KEY_LEFT: case KEY_RIGHT: {
        int *held = ev->code == KEY_LEFT ? &s->left_down : &s->right_down;
        if (ev->value == 2) break;
        *held = down;
        if (down) s->side_since = now_ms();
        break;
    }
    case KEY_BACK:
        if (press) { s->menu_since = now_ms(); s->menu_used = 0; }
        else if (!down && s->menu_since) {
            if (!s->menu_used && now_ms() - s->menu_since < HOLD_MS) s->scroll = !s->scroll;
            s->menu_since = 0;
        }
        break;
    }
    return 0;
}

/* Sideways movement while Left or Right is held. The speed depends on how
 * long the key has been held, in pixels per second: 80 px/s at first for
 * precise placement, rising to 480 px/s after about 1.5 s. Movement is
 * computed from elapsed time, not counted per tick, because the kernel's
 * timer (100 Hz) wakes the loop less often than it asks. */
static void side_tick(int ufd, struct state *s)
{
    static long long last_ms;
    static double carry;
    int dir = s->right_down - s->left_down;
    long long t = now_ms();
    if (!dir) {
        last_ms = 0;
        carry = 0;
        return;
    }
    if (!last_ms) {
        last_ms = t;
        return;
    }
    long long held = t - s->side_since;
    double speed = 80.0 + (held > 1500 ? 400.0 : 400.0 * (double)held / 1500.0);
    carry += speed * (double)(t - last_ms) / 1000.0;
    last_ms = t;
    int px = (int)carry;
    if (!px)
        return;
    carry -= px;
    if (s->scroll) {
        static double notches;
        notches += px / 40.0;                   /* one sideways scroll step per 40 px */
        if (notches >= 1.0) {
            emit(ufd, EV_REL, REL_HWHEEL, dir);
            notches -= 1.0;
            syn(ufd);
        }
        return;
    }
    emit(ufd, EV_REL, REL_X, dir * px);
    syn(ufd);
}

int main(int argc, char **argv)
{
    const char *name = "Iridium pointer";
    int fds[MAX_INPUTS], n, ufd;
    char node[300];
    struct state s;

    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--name") && i + 1 < argc) name = argv[++i];
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);

    ufd = make_mouse(name, node, sizeof node);
    if (ufd < 0) { fprintf(stderr, "iridium-pointer: no uinput (%s)\n", strerror(errno)); return 1; }
    n = open_inputs(fds);
    if (!n) { fprintf(stderr, "iridium-pointer: no Y2 buttons found\n"); return 1; }
    printf("%s\n", node);
    fflush(stdout);
    fclose(stdout);

    memset(&s, 0, sizeof s);
    while (!g_stop) {
        struct pollfd p[MAX_INPUTS];
        for (int i = 0; i < n; i++) { p[i].fd = fds[i]; p[i].events = POLLIN; p[i].revents = 0; }
        if (poll(p, (nfds_t)n, TICK_MS) < 0 && errno != EINTR) break;
        for (int i = 0; i < n; i++) {
            struct input_event ev[32];
            ssize_t got;
            if (!(p[i].revents & POLLIN)) continue;
            got = read(fds[i], ev, sizeof ev);
            for (ssize_t k = 0; k + (ssize_t)sizeof *ev <= got; k += (ssize_t)sizeof *ev) {
                const struct input_event *e = &ev[k / (ssize_t)sizeof *ev];
                if (e->type == EV_KEY) key(ufd, &s, e);
            }
        }
        side_tick(ufd, &s);
        if (s.menu_since && !s.menu_used && now_ms() - s.menu_since >= HOLD_MS) break;
    }
    for (int i = 0; i < n; i++) { ioctl(fds[i], EVIOCGRAB, 0); close(fds[i]); }
    ioctl(ufd, UI_DEV_DESTROY);
    close(ufd);
    return 0;
}
