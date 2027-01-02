/* Unit test for the portable Windows host input/toolbar logic (vpod_input.c).
 * Build and run on any host:
 *   clang -O2 -std=gnu99 -Wall -Wextra -Werror -Isrc test-input.c src/vpod_input.c -lm -o test-input && ./test-input */
#include "vpod_input.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(cond, name) do { if (!(cond)) { printf("FAIL %s (line %d)\n", name, __LINE__); fails++; } } while (0)

static int has_pos(const VpodInputAction *a, int n, int value) {
    for (int i = 0; i < n; i++)
        if (a[i].kind == VPOD_ACT_TOUCH_POS && a[i].value == value) return 1;
    return 0;
}

int main(void) {
    /* 96 counts/turn mapped onto the runner's 0..119 wire positions. */
    for (int r = 0; r < 96; r++) {
        int wire = vpod_wheel_wire_pos(r);
        CHECK(wire >= 0 && wire < 120, "wire range");
        CHECK((wire * 96) / 120 == r, "wire bijection");
    }
    CHECK(vpod_wheel_wire_pos(0) == 0 && vpod_wheel_wire_pos(24) == 30 &&
          vpod_wheel_wire_pos(48) == 60 && vpod_wheel_wire_pos(72) == 90, "wire quarters");
    CHECK(vpod_wheel_wire_pos(-1) == vpod_wheel_wire_pos(95), "wire wraps");

    /* Angles: 0 = 12 o'clock, clockwise positive in screen coordinates. */
    CHECK(vpod_wheel_raw96_from_xy(0, -1) == 0, "raw top");
    CHECK(vpod_wheel_raw96_from_xy(1, 0) == 24, "raw right");
    CHECK(vpod_wheel_raw96_from_xy(0, 1) == 48, "raw bottom");
    CHECK(vpod_wheel_raw96_from_xy(-1, 0) == 72, "raw left");
    CHECK(vpod_wheel_sector_from_xy(0, -1) == 1, "sector menu");
    CHECK(vpod_wheel_sector_from_xy(1, 0) == 2, "sector next");
    CHECK(vpod_wheel_sector_from_xy(0, 1) == 3, "sector play");
    CHECK(vpod_wheel_sector_from_xy(-1, 0) == 4, "sector prev");

    /* Trackpad surface mapped onto a virtual wheel centred on the pad. */
    double qx, qy;
    int oc, sec;
    vpod_trackpad_map(0.5, 0.5, 1.6, &qx, &qy, &oc, &sec);
    CHECK(oc && sec == 0, "trackpad centre");
    vpod_trackpad_map(0.5, 0.2, 1.6, &qx, &qy, &oc, &sec);
    CHECK(!oc && sec == 1, "trackpad top");
    vpod_trackpad_map(0.8, 0.5, 1.6, &qx, &qy, &oc, &sec);
    CHECK(!oc && sec == 2, "trackpad right");
    vpod_trackpad_map(0.5, 0.8, 1.6, &qx, &qy, &oc, &sec);
    CHECK(!oc && sec == 3, "trackpad bottom");
    vpod_trackpad_map(0.2, 0.5, 1.6, &qx, &qy, &oc, &sec);
    CHECK(!oc && sec == 4, "trackpad left");

    /* Contact: right edge -> bottom edge clockwise = 90 deg = 24 counts (30 -> 60), lift. */
    VpodVirtualWheel w;
    VpodInputAction acts[64];
    int n = vpod_trackpad_contact_down(&w, 0.8, 0.5, 1.6, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_TOUCH_POS && acts[0].value == 30, "contact down right");
    n = vpod_trackpad_contact_move(&w, 0.5, 0.8, 1.6, acts);
    CHECK(n == 24, "quarter turn emits 24 counts");
    CHECK(has_pos(acts, n, 60), "quarter turn ends at wire 60");
    CHECK(acts[0].value == 32 && acts[1].value == 33, "first steps after 30 are 32, 33");
    n = vpod_trackpad_contact_up(&w, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_TOUCH_LIFT, "drag lift");

    /* Counter-clockwise: right -> top = 24 counts back (30 -> 0). */
    n = vpod_trackpad_contact_down(&w, 0.8, 0.5, 1.6, acts);
    CHECK(n == 1 && acts[0].value == 30, "contact down right for ccw");
    n = vpod_trackpad_contact_move(&w, 0.5, 0.2, 1.6, acts);
    CHECK(n == 24 && has_pos(acts, n, 0), "counter-clockwise quarter turn ends at wire 0");
    n = vpod_trackpad_contact_up(&w, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_TOUCH_LIFT, "ccw lift");

    /* Tap on the virtual centre selects; tap on a sector presses that sector. */
    n = vpod_trackpad_contact_down(&w, 0.5, 0.5, 1.6, acts);
    CHECK(n == 0, "centre down sends nothing");
    n = vpod_trackpad_contact_up(&w, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_SELECT, "centre tap selects");
    n = vpod_trackpad_contact_down(&w, 0.5, 0.2, 1.6, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_TOUCH_POS && acts[0].value == 0, "top tap touch down");
    n = vpod_trackpad_contact_up(&w, acts);
    CHECK(n == 2 && acts[0].kind == VPOD_ACT_TOUCH_LIFT && acts[1].kind == VPOD_ACT_SECTOR &&
          acts[1].value == 1, "top tap lifts then presses Menu");

    /* Finger moving into the centre lifts the ring touch. */
    n = vpod_trackpad_contact_down(&w, 0.8, 0.5, 1.6, acts);
    CHECK(n == 1, "ring down");
    n = vpod_trackpad_contact_move(&w, 0.5, 0.5, 1.6, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_TOUCH_LIFT && !w.ring_active, "moving to centre lifts");
    n = vpod_trackpad_contact_up(&w, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_SELECT, "centre release selects");

    /* Mouse lock: relative motion moves a virtual finger around the virtual wheel. */
    vpod_vwheel_relative_begin(&w);
    n = vpod_vwheel_relative_move(&w, 60, 0, acts);
    CHECK(n == 1 && acts[0].kind == VPOD_ACT_TOUCH_POS && acts[0].value == 30, "relative right");
    n = vpod_vwheel_relative_move(&w, -60, 60, acts);
    CHECK(n == 24 && has_pos(acts, n, 60), "relative clockwise quarter turn");
    vpod_vwheel_press(&w);
    n = vpod_vwheel_release(&w, acts);
    CHECK(n == 2 && acts[0].kind == VPOD_ACT_TOUCH_LIFT && acts[1].kind == VPOD_ACT_SECTOR &&
          acts[1].value == 3, "release lifts then presses Play");

    /* Firmware-name handle: a press stays a click until 3 px of movement. */
    VpodPressDrag pd;
    memset(&pd, 0, sizeof pd);
    vpod_press_down(&pd, 100, 20);
    CHECK(!vpod_press_move(&pd, 101, 21) && pd.active && !pd.moved, "2 px jitter stays a click");
    CHECK(vpod_press_up(&pd) == 1 && !pd.active, "release inside the threshold clicks");
    vpod_press_down(&pd, 100, 20);
    CHECK(!vpod_press_move(&pd, 102, 20), "2 px horizontal stays a click");
    CHECK(vpod_press_move(&pd, 103, 20) == 1 && pd.moved, "3 px movement starts a drag");
    CHECK(!vpod_press_move(&pd, 140, 60), "further motion does not restart the drag");
    CHECK(vpod_press_up(&pd) == 0 && !pd.active && !pd.moved, "a drag never clicks");
    vpod_press_down(&pd, 100, 20);
    CHECK(vpod_press_move(&pd, 100, 17) == 1, "vertical 3 px movement starts a drag");
    vpod_press_reset(&pd);
    CHECK(!pd.active && !pd.moved && vpod_press_up(&pd) == 0, "abort clears the press");
    CHECK(vpod_press_up(&pd) == 0, "release without a press is not a click");

    /* Toolbar layout: ordered left to right, inside the bar, "+" only when supported. */
    VpodToolbar t;
    vpod_toolbar_layout(&t, 456, 92, 1);
    CHECK(t.plus_visible && t.plus.w == 20, "plus visible");
    CHECK(t.hold.x < t.sys.x && t.sys.x + t.sys.w <= t.plus.x &&
          t.plus.x + t.plus.w <= t.mute.x &&
          t.mute.x + t.mute.w <= t.vol_track.x && t.vol_track.x + t.vol_track.w <= t.battery.x &&
          t.battery.x + t.battery.w <= t.settings.x &&
          t.settings.x + t.settings.w <= t.close.x &&
          t.close.x + t.close.w <= t.toolbar.x + t.toolbar.w, "toolbar order");
    vpod_toolbar_layout(&t, 456, 92, 0);
    CHECK(!t.plus_visible && t.plus.w == 0 && t.settings.x + t.settings.w <= t.close.x &&
          t.sys.x + t.sys.w <= t.mute.x, "plus hidden");
    /* Accurate label ("iPod Classic · Acc" ~ 190 px) still fits left of the "+" button. */
    vpod_toolbar_layout(&t, 456, 190, 1);
    CHECK(t.sys.x >= t.hold.x + t.hold.w && t.sys.x + t.sys.w <= t.plus.x, "accurate pill fits");
    CHECK(t.sys.w >= 190 + 14 || t.sys.w == t.plus.x - 3 - (t.hold.x + t.hold.w + 3), "accurate pill width");

    /* Labels. */
    char buf[64];
    vpod_sys_label(buf, sizeof buf, "iPod Classic", 0, 0);
    CHECK(strcmp(buf, "iPod Classic") == 0, "sys label");
    vpod_sys_label(buf, sizeof buf, "iPod Classic", 1, 0);
    CHECK(strcmp(buf, "iPod Classic \xC2\xB7 Acc") == 0, "sys label accurate");
    vpod_sys_label(buf, sizeof buf, "iPod Classic", 1, 1);
    CHECK(strcmp(buf, "Press any key to release") == 0, "sys label capture");
    vpod_battery_label(buf, sizeof buf, 1, 1, 63);
    CHECK(strcmp(buf, "63%") == 0, "battery percent");
    vpod_battery_label(buf, sizeof buf, 1, 0, 100);
    CHECK(strcmp(buf, "AC") == 0, "battery AC");
    vpod_battery_label(buf, sizeof buf, 0, 1, 63);
    CHECK(strcmp(buf, "OFF") == 0, "battery off");

    /* Get More catalog TSV rows: kind, id, name, version, bytes, state. */
    VpodGetMoreRow rows[8];
    const char *tsv = "clickwheel\t22020\tAsphalt 4\t1.0\t4521984\tinstalled\n"
                      "game\tdemo\tDemo Game\t1.2\t200\t-\n"
                      "extension\twifi\tWi-Fi\t1.0\t500\t-\n"
                      "extension\tequalizer\tEqualizer\t0.2.1\t400\tupdate\n"
                      "bad line without tabs\n";
    int rc = vpod_get_more_parse(tsv, rows, 8);
    CHECK(rc == 3, "catalog row count hides Y2-only rows");
    CHECK(strcmp(rows[0].kind, "clickwheel") == 0 && strcmp(rows[0].id, "22020") == 0 &&
          strcmp(rows[0].name, "Asphalt 4") == 0 && strcmp(rows[0].version, "1.0") == 0 &&
          strcmp(rows[0].state, "installed") == 0, "catalog row 0");
    CHECK(strcmp(rows[1].kind, "game") == 0 && strcmp(rows[1].state, "-") == 0, "catalog row 1");
    CHECK(strcmp(rows[2].id, "equalizer") == 0 && strcmp(rows[2].state, "update") == 0, "catalog row 2");
    CHECK(vpod_get_more_excluded("wifi") && vpod_get_more_excluded("battery-percentage") &&
          !vpod_get_more_excluded("equalizer"), "Y2-only filter");
    CHECK(rows[0].bytes == 4521984LL, "catalog row carries the download size");
    CHECK(vpod_get_more_update_count(rows, rc) == 1, "one homebrew item reports [Update available]");

    /* Settings helpers preserve other keys. */
    {
        const char *sp = "/tmp/vpod-test-input-settings.ini";
        remove(sp);
        CHECK(vpod_settings_get_bool(sp, "trackpad_wheel", 1) == 1, "default trackpad on");
        CHECK(vpod_settings_get_bool(sp, "mouse_lock", 0) == 0, "default mouse lock off");
        CHECK(vpod_settings_get_int(sp, "host_volume", 100) == 100, "default volume");
        CHECK(vpod_settings_set_bool(sp, "battery_passthrough", 1) == 0, "write battery");
        CHECK(vpod_settings_set_bool(sp, "trackpad_wheel", 0) == 0, "write trackpad");
        CHECK(vpod_settings_set_bool(sp, "mouse_lock", 1) == 0, "write mouse lock");
        CHECK(vpod_settings_set_int(sp, "host_volume", 70) == 0, "write volume");
        CHECK(vpod_settings_get_bool(sp, "battery_passthrough", 0) == 1, "read battery preserved");
        CHECK(vpod_settings_get_bool(sp, "trackpad_wheel", 1) == 0, "read trackpad");
        CHECK(vpod_settings_get_bool(sp, "mouse_lock", 0) == 1, "read mouse lock");
        CHECK(vpod_settings_get_int(sp, "host_volume", 100) == 70, "read volume");
        CHECK(vpod_settings_set_int(sp, "host_volume", 35) == 0, "update volume");
        CHECK(vpod_settings_get_int(sp, "host_volume", 100) == 35, "read updated volume");
        CHECK(vpod_settings_get_bool(sp, "battery_passthrough", 0) == 1, "other keys kept");
        remove(sp);
    }

    /* XInput gamepad mapper: buttons, triggers, Start, and right-stick wheel. */
    {
        VpodGamepadState gs;
        VpodGamepadAction ga[16];
        memset(&gs, 0, sizeof gs);
        int m = vpod_gamepad_step(&gs, VPOD_PAD_A | VPOD_PAD_START, 0, 0, 0, ga, 16);
        CHECK(m == 2 && ga[0].kind == VPOD_PAD_ACT_BYTE && ga[0].value == '\n' &&
              ga[1].kind == VPOD_PAD_ACT_QUICK_MENU, "pad A + Start down");
        m = vpod_gamepad_step(&gs, VPOD_PAD_A | VPOD_PAD_START, 0, 0, 0, ga, 16);
        CHECK(m == 0, "pad held emits no repeat");
        m = vpod_gamepad_step(&gs, VPOD_PAD_X | VPOD_PAD_Y, 200, 0, 32767, ga, 16);
        CHECK(m == 3 && ga[0].value == 0 && ga[1].value == 'P' &&
              ga[2].kind == VPOD_PAD_ACT_REWIND_BACK, "pad A up, XY down, LT rewind");
        m = vpod_gamepad_step(&gs, VPOD_PAD_X, 200, 32767, 0, ga, 16);
        CHECK(m == 8 && ga[0].value == 'e' && ga[7].value == 'e', "pad right stick CW quarter turn");
        m = vpod_gamepad_step(&gs, 0, 0, 0, 0, ga, 16);
        CHECK(m == 1 && ga[0].value == 'p', "pad XY release emits p once");
    }

    if (fails) {
        printf("test-input: FAIL (%d)\n", fails);
        return 1;
    }
    printf("test-input: PASS (wire bijection, angles/sectors, trackpad contacts, mouse lock, toolbar layout, labels, catalog rows, settings)\n");
    return 0;
}
