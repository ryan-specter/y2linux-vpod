/*
 * iridium-testkeys: press the Y2's buttons from a script (automated tests).
 *
 * Creates a virtual keypad ("y2-testkeys") with the Y2's navigation keys
 * through uinput and presses them as told on a FIFO. The Iridium menu, the
 * iPod front end and the desktop pointer open every input device that has
 * these keys, so a test drives them exactly as a hand on the wheel does.
 * Start it before the program under test opens its inputs (they are opened
 * once, at start).
 *
 * Usage: iridium-testkeys [FIFO]     (default /run/iridium/keys)
 * Then write words to the FIFO, separated by spaces or new lines:
 *   up down pageup pagedown enter menu left right play power volup voldown
 *   NAME*N          press it N times (e.g. down*3)
 *   hold:NAME:MS    hold it for MS milliseconds (e.g. hold:menu:2500)
 *   down:NAME       press and keep it down (pair with up:NAME)
 *   up:NAME         release a key pressed with down:NAME
 *   wait:MS         pause
 * Each press is 60 ms down, 120 ms between presses, like a quick finger.
 * Exit: on SIGTERM; the device is removed.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop;

/* SIGTERM/SIGINT: stop after the current word. */
static void on_signal(int sig) { (void)sig; g_stop = 1; }

/* The words and their key codes. */
static const struct { const char *name; int code; } KEYS[] = {
    { "up", KEY_UP }, { "down", KEY_DOWN }, { "pageup", KEY_PAGEUP },
    { "pagedown", KEY_PAGEDOWN }, { "enter", KEY_ENTER }, { "menu", KEY_BACK },
    { "left", KEY_LEFT }, { "right", KEY_RIGHT }, { "play", KEY_PLAYPAUSE },
    { "power", KEY_POWER }, { "volup", KEY_VOLUMEUP }, { "voldown", KEY_VOLUMEDOWN },
};
#define N_KEYS (int)(sizeof KEYS / sizeof KEYS[0])

/* Send one key event and a report. */
static void key_event(int fd, int code, int value)
{
    struct input_event ev[2];
    memset(ev, 0, sizeof ev);
    ev[0].type = EV_KEY; ev[0].code = (unsigned short)code; ev[0].value = value;
    ev[1].type = EV_SYN; ev[1].code = SYN_REPORT;
    if (write(fd, ev, sizeof ev) < 0) { /* the device is gone: nothing to do */ }
}

/* The key code of a word, -1 when unknown. */
static int code_of(const char *name)
{
    for (int i = 0; i < N_KEYS; i++)
        if (!strcmp(KEYS[i].name, name))
            return KEYS[i].code;
    return -1;
}

/* Carry out one word (see the usage above). */
static void word(int fd, char *w)
{
    char *star = strchr(w, '*');
    if (!strncmp(w, "wait:", 5)) {
        usleep((useconds_t)atoi(w + 5) * 1000);
        return;
    }
    if (!strncmp(w, "hold:", 5)) {
        char *ms = strchr(w + 5, ':');
        if (!ms) return;
        *ms++ = 0;
        int code = code_of(w + 5);
        if (code < 0) return;
        key_event(fd, code, 1);
        usleep((useconds_t)atoi(ms) * 1000);
        key_event(fd, code, 0);
        usleep(120000);
        return;
    }
    if (!strncmp(w, "down:", 5) || !strncmp(w, "up:", 3)) {
        int down = w[2] == 'w';
        int code = code_of(w + (down ? 5 : 3));
        if (code < 0) return;
        key_event(fd, code, down ? 1 : 0);
        usleep(20000);
        return;
    }
    int times = 1;
    if (star) { *star = 0; times = atoi(star + 1); }
    int code = code_of(w);
    if (code < 0) { fprintf(stderr, "iridium-testkeys: unknown word %s\n", w); return; }
    for (int i = 0; i < times && !g_stop; i++) {
        key_event(fd, code, 1);
        usleep(60000);
        key_event(fd, code, 0);
        usleep(120000);
    }
}

int main(int argc, char **argv)
{
    const char *fifo = argc > 1 ? argv[1] : "/run/iridium/keys";
    struct uinput_setup us;
    /* No SA_RESTART: a stop must interrupt the wait for a writer on the FIFO. */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    int fd = open("/dev/uinput", O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        /* The Y2Linux kernel has uinput only as Iridium's module, which is
         * loaded on demand: load it once and try again. */
        if (system("insmod /data/podium/kmod/uinput.ko 2>/dev/null") != 0) { /* already loaded or missing */ }
        fd = open("/dev/uinput", O_WRONLY | O_CLOEXEC);
    }
    if (fd < 0) { perror("iridium-testkeys: /dev/uinput"); return 1; }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    for (int i = 0; i < N_KEYS; i++)
        ioctl(fd, UI_SET_KEYBIT, KEYS[i].code);
    memset(&us, 0, sizeof us);
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1d6b;
    us.id.product = 0x0105;
    snprintf(us.name, sizeof us.name, "y2-testkeys");
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        perror("iridium-testkeys: create");
        return 1;
    }
    mkdir("/run/iridium", 0755);
    unlink(fifo);
    if (mkfifo(fifo, 0600) < 0) { perror("iridium-testkeys: fifo"); return 1; }
    while (!g_stop) {
        FILE *f = fopen(fifo, "r");          /* blocks until a writer opens it */
        if (!f) { if (errno == EINTR) continue; break; }
        char w[64];
        while (!g_stop && fscanf(f, "%63s", w) == 1)
            word(fd, w);
        fclose(f);
    }
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
    unlink(fifo);
    return 0;
}
