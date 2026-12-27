#!/bin/sh
# Host test for the Alternative USB mode notice's panel light and wake keys.
#
# podium-usbd stops the guest and the selector and starts `podium-radio --usb`.
# That notice used to open the panel without lighting it or reading the keys,
# so a player that went to sleep in Alternative USB mode could not be woken.
# This test calls the real usb_screen() with the guest's idle timeout and
# brightness, and checks:
#   - entering the notice lights the panel at the stored guest level;
#   - the inherited idle timeout turns the light off;
#   - a key press wakes the light and redraws the notice;
#   - Power wakes a dark notice without toggling Hold, repeated throws;
#   - Power on a lit notice toggles Hold like the other Iridium pages;
#   - the Rockbox notice follows the same wake rules.
#
# Usage (from the repository root, in a Linux container or Linux host):
#   sh firmware/poc/tests/test-usb-alternative-wake.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }
[ -e /usr/include/linux/fb.h ] || { echo "test-usb-alternative-wake: skip (needs Linux headers)"; exit 0; }

cat > "$tmp/t.c" <<'SRC'
#define main radio_main
#include "podium-radio.c"
#undef main
#include <assert.h>
#include <dirent.h>
#include <pthread.h>

static int keys[2];
static const char *out_dir;

/* The panel's light as the hardware control shows it. */
static int light(void)
{
    int level = -1;
    assert(ir_pwr_read_number(IRIDIUM_BACKLIGHT_PATH, &level) == 0);
    return level;
}

static int frames(void)
{
    DIR *d = opendir(out_dir);
    int n = 0;
    assert(d);
    for (struct dirent *e; (e = readdir(d)); )
        if (strstr(e->d_name, ".ppm"))
            n++;
    closedir(d);
    return n;
}

static void send_key(int code, int value)
{
    struct input_event ev[2];
    memset(ev, 0, sizeof ev);
    ev[0].type = EV_KEY;
    ev[0].code = (unsigned short)code;
    ev[0].value = value;
    ev[1].type = EV_SYN;
    ev[1].code = SYN_REPORT;
    assert(write(keys[1], ev, sizeof ev) == (ssize_t)sizeof ev);
}

static void tap(int code)
{
    send_key(code, 1);
    send_key(code, 0);
}

static void wait_ms(int ms)
{
    usleep((useconds_t)ms * 1000);
}

static void *usb_thread(void *arg)
{
    usb_screen((const char *)arg);
    return NULL;
}

int main(void)
{
    test_dir = getenv("PODIUM_RADIO_TEST");
    out_dir = test_dir;
    assert(test_dir && *test_dir);
    assert(panel_open() == 0);
    assert(pipe(keys) == 0);
    input_fd[0] = keys[0];
    input_count = 1;
    menu_opened_ms = now_ms();

    /* iPod notice: starts dark, then wakes on any key and on Power. */
    assert(setenv("PODIUM_RADIO_USB_RUN_MS", "6500", 1) == 0);
    pthread_t th;
    assert(pthread_create(&th, NULL, usb_thread, "ipod") == 0);
    wait_ms(200);
    assert(light() == 19);                      /* entering lights the panel */
    int f0 = frames();
    assert(f0 > 0);
    wait_ms(1250);
    assert(light() == 0);                       /* the inherited timeout sleeps */

    tap(KEY_ENTER);
    wait_ms(200);
    assert(light() == 19);                      /* a key wakes it */
    int f1 = frames();
    assert(f1 > f0);                            /* and the notice is redrawn */

    wait_ms(1250);
    assert(light() == 0);
    int f2 = frames();
    tap(KEY_POWER);
    wait_ms(200);
    assert(light() == 19 && !ir_pwr_locked());  /* Power wakes, Hold stays off */
    int f3 = frames();
    assert(f3 > f2);

    wait_ms(400);                               /* outside the 300 ms debounce */
    tap(KEY_POWER);
    wait_ms(200);
    assert(light() == 19 && ir_pwr_locked());   /* lit Power toggles Hold */

    wait_ms(1250);
    assert(light() == 0);
    tap(KEY_POWER);
    wait_ms(200);
    assert(light() == 19 && ir_pwr_locked());   /* dark Power only wakes it */
    pthread_join(th, NULL);
    puts("PASS ipod notice: lights, sleeps, wakes on key and Power, Hold");

    /* Rockbox notice on the same panel: same wake rules. */
    assert(ir_pwr_write_number(IRIDIUM_BACKLIGHT_PATH, 0) == 0);
    ir_pwr_set_locked(0);
    assert(setenv("PODIUM_RADIO_USB_RUN_MS", "2300", 1) == 0);
    assert(pthread_create(&th, NULL, usb_thread, "rockbox") == 0);
    wait_ms(200);
    assert(light() == 19);
    wait_ms(1250);
    assert(light() == 0);
    int f4 = frames();
    tap(KEY_DOWN);
    wait_ms(200);
    assert(light() == 19);
    assert(frames() > f4);
    pthread_join(th, NULL);
    puts("PASS rockbox notice: lights, sleeps and wakes");
    return 0;
}
SRC

mkdir -p "$tmp/state" "$tmp/out"
echo 0 > "$tmp/light"
echo 19 > "$tmp/state/backlight-level"
echo 1 > "$tmp/state/backlight-timeout"
cc -std=gnu99 -O1 -w -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -DIRIDIUM_BACKLIGHT_PATH="\"$tmp/light\"" \
    -DIRIDIUM_POWER_STATE_DIR="\"$tmp/state\"" \
    -DIRIDIUM_POWER_HOLD_FILE="\"$tmp/hold\"" \
    -o "$tmp/t" "$tmp/t.c" -lm -lpthread ||
    fail "podium-radio does not build on the host"
PODIUM_RADIO_TEST="$tmp/out" IRIDIUM_UPSCALE=1 IRIDIUM_ENHANCE=1 IRIDIUM_THEME=light \
    "$tmp/t" || fail "Alternative USB notice did not light, sleep and wake as expected"
echo "test-usb-alternative-wake: ok"
