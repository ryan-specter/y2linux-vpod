#!/bin/sh
# Host test for the light and the Hold switch on Iridium's own screens: the
# selector's real key_press() and run_progress() (podium-conduit.c) with the
# rules of iridium-power.h, fed from a pipe instead of the keypad.
#
# Checks: the light goes off after the time the iPod software used; a press on
# a dark page lights it and does nothing else, the next one works; a page that
# is working stays lit however long it takes; Power locks, a locked page takes
# no other key, and Power unlocks.
#
# Usage: docker run --rm -v "$PWD":/w -w /w vpod-arm:latest \
#            sh firmware/poc/tests/test-host-power.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }
[ -e /usr/include/linux/fb.h ] || { echo "test-host-power: skip (needs Linux headers)"; exit 0; }

cat > "$tmp/t.c" <<'SRC'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <assert.h>

static int keys[2];     /* the pipe the "keypad" writes to */

/* What the panel's light is set to now. */
static int light(void)
{
    int level = -1;
    assert(ir_pwr_read_number(IRIDIUM_BACKLIGHT_PATH, &level) == 0);
    return level;
}

/* One key going down and up again. */
static void tap(int code)
{
    struct input_event e[2];
    memset(e, 0, sizeof e);
    e[0].type = e[1].type = EV_KEY;
    e[0].code = e[1].code = (unsigned short)code;
    e[0].value = 1;
    assert(write(keys[1], e, sizeof e) == (ssize_t)sizeof e);
}

/* Let the page sit for ms milliseconds without a key. */
static void idle(struct inputs *in, int ms)
{
    long long end = now_ms() + ms;
    while (now_ms() < end)
        assert(key_press(in, 50) == 0);
}

int main(void)
{
    static struct panel p;
    struct inputs in;
    char out[64];
    p.fd = -1;
    p.width = 480; p.height = 360; p.bpp = 32; p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    assert(p.mem && ui_open(&p) == 0 && pipe2(keys, O_NONBLOCK) == 0);
    memset(&in, 0, sizeof in);
    in.fd[0] = keys[0];
    in.count = 1;
    in.opened_ms = now_ms() - 1000;
    assert(ir_pwr_write_state("backlight-timeout", 1) == 0);
    assert(ir_pwr_write_state("backlight-level", 19) == 0);

    backlight_menu();
    assert(light() == 19);                          /* the iPod's own brightness */
    idle(&in, 1300);
    assert(light() == 0 && ir_pwr_host_dark());     /* and its own time-out */

    tap(KEY_ENTER);
    assert(key_press(&in, 50) == 0);                /* used up by the light */
    assert(light() == 19 && !key_q_count);
    tap(KEY_ENTER);
    assert(key_press(&in, 50) == KEY_ENTER);        /* now it chooses */

    assert(run_progress(&p, "Test", "sleep 2.3", out, sizeof out) == 0);
    assert(light() == 19);                          /* lit for longer than the time-out */
    idle(&in, 1300);
    assert(light() == 0);

    tap(KEY_POWER);
    key_press(&in, 50);
    assert(light() == 19 && !ir_pwr_locked());      /* a dark page: Power only lights it */
    usleep(400000);
    tap(KEY_POWER);
    key_press(&in, 50);
    assert(ir_pwr_locked());
    tap(KEY_ENTER);
    assert(key_press(&in, 50) == 0 && !key_q_count);
    usleep(400000);
    tap(KEY_POWER);
    key_press(&in, 50);
    assert(!ir_pwr_locked());
    tap(KEY_ENTER);
    assert(key_press(&in, 50) == KEY_ENTER);
    puts("test-host-power: PASS (time-out, first press, working page, Hold)");
    return 0;
}
SRC
mkdir -p "$tmp/state"
echo 0 > "$tmp/light"
cc -O1 -w -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -DIRIDIUM_BACKLIGHT_PATH="\"$tmp/light\"" -DIRIDIUM_POWER_STATE_DIR="\"$tmp/state\"" \
    -DIRIDIUM_POWER_HOLD_FILE="\"$tmp/hold\"" -o "$tmp/t" "$tmp/t.c" -lm -lpthread ||
    fail "the selector does not build on the host"
"$tmp/t" || fail "the light or Hold rules changed"
