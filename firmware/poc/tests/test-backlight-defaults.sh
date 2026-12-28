#!/bin/sh
# Host test for the backlight defaults and timeout values Iridium inherits
# from iPod classic/OSOS, RepriseOS and Rockbox (iridium-power.h).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

cat > "$tmp/t.c" <<'SRC'
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include "iridium-power.h"

static int read_int(const char *path)
{
    int v = -1;
    assert(ir_pwr_read_number(path, &v) == 0);
    return v;
}

int main(void)
{
    /* Defaults: Rockbox 5 s, iPod classic / OSOS / RepriseOS 10 s. */
    assert(ir_pwr_default_timeout_ms(1) == 5000);
    assert(ir_pwr_default_timeout_ms(0) == 10000);
    assert(ir_pwr_default_timeout_ms(0) == IR_PWR_DEFAULT_TIMEOUT_MS);

    /* Learned durations: Rockbox 1..90 s (or more), OSOS 2..30 s, Never has no
     * light-off event. One hour is the stored ceiling. */
    assert(!ir_pwr_timeout_learnable(0));
    assert(!ir_pwr_timeout_learnable(999));
    assert(ir_pwr_timeout_learnable(1000));
    assert(ir_pwr_timeout_learnable(2000));
    assert(ir_pwr_timeout_learnable(5000));
    assert(ir_pwr_timeout_learnable(30000));
    assert(ir_pwr_timeout_learnable(45000));
    assert(ir_pwr_timeout_learnable(3600000));
    assert(!ir_pwr_timeout_learnable(3600001));

    const char *tfile = IRIDIUM_POWER_STATE_DIR "/backlight-timeout";
    const char *lfile = IRIDIUM_POWER_STATE_DIR "/backlight-level";

    /* No stored timeout: the host uses the 10 s iPod/RepriseOS default, not
     * Always On. */
    unlink(tfile);
    assert(ir_pwr_stored_timeout_ms() == -1);
    assert(ir_pwr_timeout_ms() == 10000);

    /* A Rockbox 45 s setting is kept and inherited. */
    ir_pwr_save_timeout_ms(45000);
    assert(read_int(tfile) == 45);
    assert(ir_pwr_stored_timeout_ms() == 45000);
    usleep(1100000);
    assert(ir_pwr_timeout_ms() == 45000);

    /* Rockbox can set 1 s; a small positive value must not round to 0. */
    ir_pwr_save_timeout_ms(1500);
    assert(ir_pwr_stored_timeout_ms() == 2000);
    ir_pwr_save_timeout_ms(100);
    assert(ir_pwr_stored_timeout_ms() == 1000);

    /* One hour is the maximum stored value. */
    ir_pwr_save_timeout_ms(7200000);
    assert(read_int(tfile) == 3600);
    assert(ir_pwr_stored_timeout_ms() == 3600000);

    /* 0 is the guest's explicit Never/Always On setting: host screens must not
     * invent a timeout. Absent is the default, 0 is never. */
    ir_pwr_save_timeout_ms(0);
    assert(read_int(tfile) == 0);
    assert(ir_pwr_stored_timeout_ms() == 0);
    usleep(1100000);
    assert(ir_pwr_timeout_ms() == 0);

    /* Brightness: full only when no guest level is stored, else the guest's. */
    unlink(lfile);
    assert(ir_pwr_host_level() == 32);
    ir_pwr_save_level(19);
    assert(ir_pwr_host_level() == 19);
    assert(ir_pwr_stored_level() == 19);

    /* A host wake uses the inherited brightness, and Power on a dark screen
     * only wakes it; the next press on the lit screen toggles Hold. */
    ir_pwr_write_state("backlight-level", 19);
    ir_pwr_host_state.inited = 0;
    ir_pwr_host_state.dark = 0;
    ir_pwr_host_state.last_power_ms = -1000000;
    ir_pwr_host_enter();
    assert(read_int(IRIDIUM_BACKLIGHT_PATH) == 19);
    ir_pwr_host_state.dark = 1;
    ir_pwr_backlight_write(0);
    assert(ir_pwr_host_power_press() == 0);
    assert(read_int(IRIDIUM_BACKLIGHT_PATH) == 19);
    assert(!ir_pwr_locked());
    usleep(400000);
    assert(ir_pwr_host_power_press() == 1 && ir_pwr_locked());
    usleep(400000);
    assert(ir_pwr_host_power_press() == 0 && !ir_pwr_locked());

    puts("test-backlight-defaults: ok (defaults, 1 s..1 h, Never, brightness, lock wake)");
    return 0;
}
SRC

cc -O2 -Wall -Wextra -Werror -I"$poc" \
    -DIRIDIUM_BACKLIGHT_PATH="\"$tmp/light\"" \
    -DIRIDIUM_POWER_STATE_DIR="\"$tmp/state\"" \
    -DIRIDIUM_POWER_HOLD_FILE="\"$tmp/hold\"" \
    -o "$tmp/test-backlight-defaults" "$tmp/t.c"
mkdir -p "$tmp/state"
echo 0 > "$tmp/light"
"$tmp/test-backlight-defaults"
