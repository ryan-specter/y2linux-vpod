/*
 * podium-reborn — run the stock Reborn player for the Podium menu.
 *
 * podium-conduit starts this program when the Linux entry is chosen. It
 * starts the player the same way Y2Linux starts it at boot, using the stock
 * start script the vPod image keeps as /etc/init.d/reborn.disabled, and then
 * watches the navigation buttons. Holding Menu for two seconds stops the
 * player and exits; the conduit has been waiting for this process and draws
 * the Podium menu again.
 *
 * The watcher opens the event devices read-only and never grabs them, so
 * Reborn receives the same keys and keeps its own Back behaviour. It does
 * not need the guest, the vPod drive or the USB port: the gesture works
 * whenever the player runs.
 *
 * If the player is not installed or its start script is missing, the watcher
 * still runs, so the Menu hold can still leave, and a damaged image is not
 * trapped. It never starts anything else and never touches the radio, power,
 * storage or the network.
 *
 * Environment:
 *   PODIUM_INPUT_DIR      event devices or a test directory (default
 *                         /dev/input). Every regular file or FIFO whose name
 *                         starts with "event" is opened.
 *   PODIUM_REBORN_START   the start script (default
 *                         /etc/init.d/reborn.disabled). "none" skips starting
 *                         the player, which keeps a host test offline.
 *
 * Exit: 0 after a Menu hold or a stop request, 1 when no input can be opened.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "iridium-click.h"
#include "podium-config.h"

#define DEFAULT_INPUT_DIR  "/dev/input"
#define DEFAULT_START      "/etc/init.d/reborn.disabled"
#define SUPERVISE_PATH     "/usr/libexec/reborn-supervise"
#define REBORN_BIN         "/usr/bin/reborn"
#define USBD_BIN           "/usr/bin/podium-usbd"
#define USBD_PID           "/run/podium-usbd.pid"
#define LOG_PATH           "/data/podium/logs/reborn.log"
#define VPOD_MOUNT_TOOL    "/usr/bin/iridium-vpod"     /* shows the vPod drive to Linux */
#define VPOD_MUSIC_DIR     "/data/music/iPod"          /* inside Reborn's internal music folder */
/* Preload the ALSA tap so Reborn's music can be sent to a Wi-Fi receiver.
 * The stock start script and the binary both inherit this environment. */
#define WIRELESS_TAP       "/usr/lib/podium-wireless-tap.so"
#define HOLD_MS            1500          /* shorter hold returns reliably even with wheel noise */
#define REBORN_QM_HOLD_MS  3000          /* exclusive Reborn GUI mode: Menu+Select or Power held 3 s */
#define REBORN_GUI_FLAG    "/data/iridium/reborn-gui-mode"
#define RADIO_TOOL         "/usr/bin/podium-radio"
#define MAX_INPUTS         32
#define POLL_MS            100           /* the hold is checked at this rate */
#define STOP_WAIT_MS       4000          /* Reborn gets this long to stop */

/* Set by SIGTERM/SIGINT; the loop stops Reborn and exits at a safe point. */
static volatile sig_atomic_t stop_requested;

/* 1: stop the vPod layer's background software while Reborn runs. */
static int vpod_quiesce = 1;

/* Record a stop request without doing work in the signal handler. */
static void on_stop(int signo)
{
    (void)signo;
    stop_requested = 1;
}

/* Append one line to the handoff log and stderr, rotating at 64 KiB. */
static void logline(const char *fmt, ...)
{
    va_list ap;
    struct stat st;
    FILE *file;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > 65536) {
        char old[sizeof LOG_PATH + 8];
        snprintf(old, sizeof(old), "%s.old", LOG_PATH);
        rename(LOG_PATH, old);
    }
    file = fopen(LOG_PATH, "ae");
    va_start(ap, fmt);
    if (file) {
        vfprintf(file, fmt, ap);
        fputc('\n', file);
        fclose(file);
    }
    va_end(ap);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* Milliseconds on the monotonic clock; wall-clock changes must not end a hold. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Run a start/stop script and wait for it. Returns its exit code, or -1 when
 * it could not be started. The scripts detach the real process themselves. */
static int run_script(const char *path, const char *action)
{
    pid_t pid = fork();
    int status;

    if (pid < 0) {
        logline("podium-reborn: fork failed: %s", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        execl(path, path, action, (char *)NULL);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }
    if (!WIFEXITED(status))
        return -1;
    return WEXITSTATUS(status);
}

/* Read a pid from a one-line pid file. Returns 0 when absent or malformed. */
static pid_t read_pid(const char *path)
{
    char text[32] = {0};
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n;

    if (fd < 0)
        return 0;
    n = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    return (pid_t)strtol(text, NULL, 10);
}

/* True while the process exists. */
static int alive(pid_t pid)
{
    return pid > 0 && kill(pid, 0) == 0;
}

/* Start the stock player. The image keeps Y2Linux's S90reborn as
 * reborn.disabled so the conduit can run instead at boot; starting it here
 * uses the same supervisor, directories and boot gate as a normal start.
 * Without the script the supervisor itself is enough for a hand-built image.
 * Starting is best effort: the watcher stays alive so Menu can still leave. */
static void start_reborn(const char *script)
{
    if (access(WIRELESS_TAP, R_OK) == 0)
        setenv("LD_PRELOAD", WIRELESS_TAP, 1);
    if (strcmp(script, "none") == 0) {
        logline("podium-reborn: start skipped (PODIUM_REBORN_START=none)");
        return;
    }
    if (access(script, X_OK) == 0) {
        int rc = run_script(script, "start");
        logline("podium-reborn: %s start exited %d", script, rc);
        return;
    }
    if (access(SUPERVISE_PATH, X_OK) == 0 && access(REBORN_BIN, X_OK) == 0) {
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            execl(SUPERVISE_PATH, SUPERVISE_PATH, (char *)NULL);
            _exit(127);
        }
        if (pid > 0)
            logline("podium-reborn: started %s directly (pid %d)", SUPERVISE_PATH, (int)pid);
        else
            logline("podium-reborn: fork failed: %s", strerror(errno));
        return;
    }
    logline("podium-reborn: Reborn is not installed; watching for the Menu hold only");
}

/* Stop the player through the stock script, then make sure the supervisor
 * and its child are gone even if the script was missing or failed. The
 * supervisor's TERM trap stops Reborn, so it goes first. */
static void stop_reborn(const char *script)
{
    pid_t supervisor, child;

    if (strcmp(script, "none") != 0 && access(script, X_OK) == 0) {
        int rc = run_script(script, "stop");
        if (rc != 0)
            logline("podium-reborn: %s stop exited %d", script, rc);
    }
    supervisor = read_pid("/run/reborn/supervisor.pid");
    child = read_pid("/run/reborn/process.pid");
    if (alive(supervisor))
        kill(supervisor, SIGTERM);
    if (alive(child))
        kill(child, SIGTERM);
    for (int waited = 0; waited < STOP_WAIT_MS; waited += POLL_MS) {
        if (!alive(supervisor) && !alive(child))
            break;
        usleep(POLL_MS * 1000);
    }
    if (alive(supervisor))
        kill(supervisor, SIGKILL);
    if (alive(child))
        kill(child, SIGKILL);
    logline("podium-reborn: Reborn stopped");
}

/* 1 when the process's comm is exactly name (a shell script's is "sh"). */
static int comm_is(pid_t pid, const char *name)
{
    char path[32], comm[32];
    ssize_t n;
    int fd;

    snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    n = read(fd, comm, sizeof(comm) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    comm[n] = 0;
    comm[strcspn(comm, "\n")] = 0;
    return strcmp(comm, name) == 0;
}

/* The vPod program this pid is, or NULL when it is not one of them. */
static const char *stray_name(pid_t pid)
{
    if (comm_is(pid, "runner-y2"))
        return "runner-y2";
    if (comm_is(pid, "podium-emulator"))
        return "podium-emulator";
    if (comm_is(pid, "aplay"))
        return "aplay";
    return NULL;
}

/* Stop guest runtime or audio left by an unclean stop. Only these three
 * programs are matched; platform daemons, the conduit and the stub are
 * never touched. */
static void stop_strays(void)
{
    for (int pass = 0; pass < 2; pass++) {
        DIR *d = opendir("/proc");
        struct dirent *e;
        int found = 0;

        if (!d)
            return;
        while ((e = readdir(d)) != NULL) {
            char *end;
            long v = strtol(e->d_name, &end, 10);
            const char *name;

            if (*e->d_name == 0 || *end != 0 || v <= 1)
                continue;
            name = stray_name((pid_t)v);
            if (!name)
                continue;
            found = 1;
            if (pass == 0)
                logline("podium-reborn: stopping stray %s (pid %ld)", name, v);
            kill((pid_t)v, pass == 0 ? SIGTERM : SIGKILL);
        }
        closedir(d);
        if (!found)
            break;
        usleep(300000);
    }
}

/* Stop the vPod layer's background software before the player gets the CPU:
 * the USB disk supervisor on the real port, and any guest runtime or audio
 * process left behind. Nothing platform-owned (MTP, radio, SSH, power) is
 * touched; MTP stays so the drive is reachable from the menu. */
static void stop_vpod(void)
{
    pid_t pid;

    if (!vpod_quiesce) {
        logline("podium-reborn: vPod quiesce skipped");
        return;
    }
    pid = read_pid(USBD_PID);
    if (alive(pid)) {
        kill(pid, SIGTERM);
        for (int i = 0; i < 30 && alive(pid); i++)
            usleep(100000);
        if (alive(pid))
            kill(pid, SIGKILL);
        logline("podium-reborn: vPod USB disk supervisor stopped");
    }
    unlink(USBD_PID);
    stop_strays();
    logline("podium-reborn: vPod software stopped for Reborn");
}

/* Give the menu its USB disk mode back after Reborn ends. */
static void start_vpod(void)
{
    pid_t pid;

    if (!vpod_quiesce)
        return;
    if (alive(read_pid(USBD_PID)))
        return;
    if (access(USBD_BIN, X_OK) != 0) {
        logline("podium-reborn: %s is not installed", USBD_BIN);
        return;
    }
    pid = fork();
    if (pid == 0) {
        setsid();
        execl(USBD_BIN, USBD_BIN, (char *)NULL);
        _exit(127);
    }
    if (pid > 0)
        logline("podium-reborn: vPod USB disk supervisor restarted (pid %d)", (int)pid);
    else
        logline("podium-reborn: cannot restart the USB disk supervisor: %s", strerror(errno));
}

/* Open every event device in dir. Regular files and FIFOs are accepted as
 * well, so the hold can be tested without hardware. Returns the count. */
static int inputs_open(const char *dir, int *fds, int max)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int count = 0;

    if (!d) {
        logline("podium-reborn: cannot open %s: %s", dir, strerror(errno));
        return 0;
    }
    while ((e = readdir(d)) != NULL && count < max) {
        size_t len;
        char *path;
        int fd;

        if (strncmp(e->d_name, "event", 5) != 0)
            continue;
        /* Events are opened by name: the numbers differ between kernels and
         * a board revision may add one. The path is measured, not guessed, so
         * a long test directory cannot be truncated into the wrong device. */
        len = strlen(dir) + 1 + strlen(e->d_name) + 1;
        path = malloc(len);
        if (!path)
            break;
        snprintf(path, len, "%s/%s", dir, e->d_name);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        free(path);
        if (fd < 0)
            continue;
        fds[count++] = fd;
    }
    closedir(d);
    return count;
}

/* Return 1 when evdev key code acts as the Menu/Back leave button. */
static int is_menu_key(unsigned code)
{
    return code == KEY_BACK || code == KEY_MENU || code == KEY_ESC;
}

/* Return 1 when evdev key code is Select/OK. */
static int is_select_key(unsigned code)
{
    return code == KEY_ENTER || code == KEY_KPENTER;
}

/* Return 1 when evdev key code is Power. */
static int is_power_key(unsigned code)
{
    return code == KEY_POWER;
}

/* Return 1 when exclusive Reborn GUI mode is enabled (file holds "on" or "1"). */
static int reborn_gui_mode(void)
{
    const char *path = getenv("PODIUM_REBORN_GUI_MODE");
    char b[16] = {0};
    int fd = open(path && *path ? path : REBORN_GUI_FLAG, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    return n > 0 && (b[0] == '1' || (b[0] == 'o' && b[1] == 'n'));
}

/* Open Iridium's Quick Menu over Reborn without stopping the player. */
static void spawn_quick_menu(void)
{
    if (access(RADIO_TOOL, X_OK) != 0) {
        logline("podium-reborn: %s is not installed", RADIO_TOOL);
        return;
    }
    pid_t pid = fork();
    int st = 0;
    if (pid == 0) {
        execl(RADIO_TOOL, "podium-radio", (char *)NULL);
        _exit(127);
    }
    if (pid > 0) {
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
            ;
        logline("podium-reborn: Quick Menu closed (status 0x%x)", st);
    } else {
        logline("podium-reborn: Quick Menu fork failed: %s", strerror(errno));
    }
}

/* Return 1 for capacitive wheel / volume / touch events that frequently fire
 * underneath a thumb holding Menu and must not reset the hold timer. */
static int is_wheel_or_aux_key(unsigned code)
{
    return code == KEY_UP || code == KEY_DOWN ||
           code == KEY_PAGEUP || code == KEY_PAGEDOWN ||
           code == KEY_VOLUMEUP || code == KEY_VOLUMEDOWN ||
           code == BTN_TOUCH;
}

/* Pure hold decision: 0 = keep watching, 1 = exit to selector, 2 = open Quick Menu. */
static int reborn_hold_action(int exclusive, int menu_down, int select_down,
                              int power_down, long long held_ms)
{
    if (exclusive) {
        if ((power_down || (menu_down && select_down)) && held_ms >= REBORN_QM_HOLD_MS)
            return 2;
        return 0;
    }
    return menu_down && held_ms >= HOLD_MS ? 1 : 0;
}

/* Watch the keys until Menu has been held long enough (or in exclusive Reborn
 * GUI mode, Menu+Select or Power held 3 s continuously opens Quick Menu so
 * Reborn's own power menu keeps working).
 *
 * Only a press seen here starts the timer: a key already down when the
 * player starts (a stuck contact, a key held during the handoff) must not
 * leave by itself. Intentional button chords cancel the gesture, whereas
 * capacitive wheel events under the thumb do not. Includes EVIOCGKEY hardware
 * polling as backup if a key event is missed across nodes. */
static void watch_hold(int *fds, int count)
{
    long long down_ms = 0;
    int menu_down = 0, select_down = 0, power_down = 0;
    int qm_fired = 0;
    int hw_init = 0;
    int prev_hw = 0;
    int exclusive = reborn_gui_mode();

    if (exclusive)
        logline("podium-reborn: exclusive Reborn GUI mode (Menu+Select or Power 3s -> Quick Menu)");

    while (!stop_requested) {
        struct pollfd pfd[MAX_INPUTS];
        int ready;

        for (int i = 0; i < count; i++) {
            pfd[i].fd = fds[i];
            pfd[i].events = POLLIN;
            pfd[i].revents = 0;
        }
        ready = poll(pfd, (nfds_t)count, POLL_MS);
        if (ready < 0 && errno != EINTR) {
            logline("podium-reborn: poll failed: %s", strerror(errno));
            return;
        }
        for (int i = 0; i < count && ready > 0; i++) {
            struct input_event ev[16];
            ssize_t bytes;

            if (!(pfd[i].revents & POLLIN))
                continue;
            bytes = read(fds[i], ev, sizeof(ev));
            for (ssize_t n = 0; n + (ssize_t)sizeof(*ev) <= bytes;
                 n += (ssize_t)sizeof(*ev)) {
                const struct input_event *key = &ev[n / (ssize_t)sizeof(*ev)];
                if (key->type != EV_KEY)
                    continue;
                /* Reborn reads the same keys; this watcher only adds the
                 * Iridium click, so the player itself stays unmodified. */
                if (key->value != 0 && key->code != KEY_POWER)
                    click();
                if (is_menu_key(key->code)) {
                    if (key->value == 1 || (key->value == 2 && !menu_down)) {
                        menu_down = 1;
                        if (!exclusive && down_ms == 0)
                            down_ms = now_ms();
                    } else if (key->value == 0) {
                        menu_down = 0;
                        if (!exclusive)
                            down_ms = 0;
                    }
                } else if (is_select_key(key->code)) {
                    if (key->value == 1 || (key->value == 2 && !select_down))
                        select_down = 1;
                    else if (key->value == 0)
                        select_down = 0;
                    if (!exclusive && key->value == 1)
                        down_ms = 0;
                } else if (is_power_key(key->code)) {
                    if (key->value == 1 || (key->value == 2 && !power_down))
                        power_down = 1;
                    else if (key->value == 0)
                        power_down = 0;
                    if (!exclusive && key->value == 1)
                        down_ms = 0;
                } else if (!exclusive && key->value == 1 && !is_wheel_or_aux_key(key->code)) {
                    down_ms = 0;
                }
                if (exclusive) {
                    if (power_down || (menu_down && select_down)) {
                        if (down_ms == 0) {
                            down_ms = now_ms();
                            qm_fired = 0;
                        }
                    } else {
                        down_ms = 0;
                        qm_fired = 0;
                    }
                }
            }
        }
        if (!exclusive) {
            int hw_valid = 0, hw_down = 0;
            for (int i = 0; i < count; i++) {
                unsigned long keys[KEY_MAX / (8 * sizeof(long)) + 1];
                memset(keys, 0, sizeof(keys));
                if (ioctl(fds[i], EVIOCGKEY(sizeof(keys)), keys) >= 0) {
                    hw_valid = 1;
                    const unsigned codes[3] = { KEY_BACK, KEY_MENU, KEY_ESC };
                    for (int c = 0; c < 3; c++) {
                        unsigned k = codes[c];
                        if ((keys[k / (8 * sizeof(long))] >> (k % (8 * sizeof(long)))) & 1UL)
                            hw_down = 1;
                    }
                }
            }
            if (hw_valid) {
                if (!hw_init) {
                    hw_init = 1;
                    prev_hw = hw_down;
                } else {
                    if (hw_down && !prev_hw && down_ms == 0)
                        down_ms = now_ms();
                    else if (!hw_down && prev_hw)
                        down_ms = 0;
                    prev_hw = hw_down;
                }
            }
        }
        if (down_ms) {
            int act = reborn_hold_action(exclusive, menu_down || !exclusive,
                                         select_down, power_down, now_ms() - down_ms);
            if (act == 1) {
                logline("podium-reborn: Menu held %d ms; returning to the Podium menu", HOLD_MS);
                return;
            }
            if (act == 2 && !qm_fired) {
                qm_fired = 1;
                logline("podium-reborn: 3s hold detected; opening Quick Menu");
                spawn_quick_menu();
                down_ms = 0;
                menu_down = select_down = power_down = 0;
                exclusive = reborn_gui_mode();
            }
        }
    }
}

int main(void)
{
    const char *dir = getenv("PODIUM_INPUT_DIR");
    const char *script = getenv("PODIUM_REBORN_START");
    const char *quiesce = getenv("PODIUM_VPOD_QUIESCE");
    struct sigaction action;
    int fds[MAX_INPUTS];
    int count;

    if (!dir || !*dir)
        dir = DEFAULT_INPUT_DIR;
    if (!script || !*script)
        script = DEFAULT_START;
    if (quiesce && strcmp(quiesce, "0") == 0)
        vpod_quiesce = 0;

    /* Reborn gets its own extension state and audio route. Its own settings
     * remain in the stock /data/reborn layout; this only selects the folder
     * the Wireless page and the ALSA tap use while Reborn is the foreground
     * system. The stock start script is not changed. */
    podium_config_activate("reborn");
    logline("podium-reborn: config %s", getenv("PODIUM_CONFIG_DIR"));

    /* The conduit is the parent. If it dies (a crash, a forced stop), this
     * watcher must not leave Reborn running on a panel nobody can reach. */
    prctl(PR_SET_PDEATHSIG, SIGTERM);

    memset(&action, 0, sizeof(action));
    action.sa_handler = on_stop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    signal(SIGPIPE, SIG_IGN);

    count = inputs_open(dir, fds, MAX_INPUTS);
    if (count == 0) {
        logline("podium-reborn: no event devices in %s", dir);
        return 1;
    }
    logline("podium-reborn: watching %d event device(s) in %s", count, dir);
    stop_vpod();
    /* Reborn plays the vPod drive's music as well: its data volume appears
     * read-only in Reborn's internal music folder while Reborn runs (no
     * iPod system runs then, so nothing else writes it). */
    if (access(VPOD_MOUNT_TOOL, X_OK) == 0 &&
        system(VPOD_MOUNT_TOOL " mount " VPOD_MUSIC_DIR " ro >/dev/null 2>&1") == 0)
        logline("podium-reborn: the vPod drive is in %s", VPOD_MUSIC_DIR);
    start_reborn(script);
    watch_hold(fds, count);
    stop_reborn(script);
    if (access(VPOD_MOUNT_TOOL, X_OK) == 0 &&
        system(VPOD_MOUNT_TOOL " umount " VPOD_MUSIC_DIR " >/dev/null 2>&1") != 0)
        logline("podium-reborn: the vPod drive did not unmount cleanly");
    start_vpod();
    for (int i = 0; i < count; i++)
        close(fds[i]);
    return 0;
}
