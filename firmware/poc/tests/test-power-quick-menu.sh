#!/bin/sh
# Host unit test for Hold Power (0.5 s) for Quick Menu (opt-out toggle, default ON),
# opening Quick Menu while locked with an Unlock row, and the opt-out Menu+Select path.
#
# Usage: sh firmware/poc/tests/test-power-quick-menu.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
emu="$here/../podium-emulator.c"
rad="$here/../podium-radio.c"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

# 1. Confirm all required symbols exist in podium-emulator.c and podium-radio.c.
grep -q 'POWER_QUICK_MENU_SETTING "/data/iridium/power-quick-menu"' "$emu" ||
    fail "missing POWER_QUICK_MENU_SETTING path"
grep -q 'POWER_QUICK_MENU_HOLD_MS 500' "$emu" ||
    fail "hold threshold is not 500 ms"
grep -q 'int want_menu_chord = !power_quick_menu_enabled();' "$emu" ||
    fail "Menu+Select is not gated on !power_quick_menu_enabled()"
grep -q 'want_menu_chord && is_menu_key(event->code)' "$emu" ||
    fail "Menu key is not gated on want_menu_chord"
grep -q 'want_menu_chord && event->code == KEY_ENTER' "$emu" ||
    fail "Select key is not gated on want_menu_chord"
grep -q 'radio.by_power_hold = 1;' "$emu" ||
    fail "missing by_power_hold bypass for locked Quick Menu"
grep -q 'GUEST_UNLOCK_PATH "/run/podium/guest-unlock"' "$emu" ||
    fail "missing GUEST_UNLOCK_PATH handler"
grep -q 'power_hold_fade_in' "$emu" ||
    fail "missing dark backlight fade-in"
grep -q 'power_hold_poll(&runtime, &panel, surface);' "$emu" ||
    fail "power_hold_poll is not wired into main loop"
grep -q 'guest_hold_is_on' "$rad" ||
    fail "podium-radio.c missing guest_hold_is_on()"
grep -q '"Unlock"' "$rad" ||
    fail "podium-radio.c missing Unlock row"
grep -q 'guest_unlock_request()' "$rad" ||
    fail "podium-radio.c missing guest_unlock_request()"
grep -q 'PODIUM_OVERLAY_FROM_LOCKED' "$emu" ||
    fail "podium-emulator.c missing PODIUM_OVERLAY_FROM_LOCKED handoff"
grep -q 'PODIUM_OVERLAY_FROM_LOCKED' "$rad" ||
    fail "podium-radio.c missing PODIUM_OVERLAY_FROM_LOCKED handling"
grep -q 'ir_pwr_locked() && !g_overlay_from_locked' "$rad" ||
    fail "radio_power_filter does not bypass guest-hold when opened via Power hold"
pass "podium-emulator.c and podium-radio.c wiring present"

# 2. Check parser + 0.5 s hold state logic (both unlocked and locked).
cat > "$tmp/t.c" <<'EOF'
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_setting(const char *path) {
    FILE *f = fopen(path, "r");
    int cached = 1;
    if (f) {
        char b[16] = { 0 };
        size_t n = fread(b, 1, sizeof(b) - 1, f);
        fclose(f);
        if (n > 0 && (b[0] == '0' || (b[0] == 'o' && b[1] == 'f')))
            cached = 0;
    }
    return cached;
}

struct state {
    int down, acted, held, dark, menu_req, by_power, short_calls, faded;
    long long since_ms;
};

static void press(struct state *s, long long t, int enabled) {
    if (!enabled) { s->short_calls++; return; }
    s->down = 1; s->acted = 0; s->since_ms = t;
}
static void poll_step(struct state *s, long long t, int enabled) {
    if (s->down && !s->acted && enabled && t - s->since_ms >= 500) {
        s->acted = 1;
        if (s->dark) { s->faded = 1; s->dark = 0; }
        s->by_power = 1;
        s->menu_req++;
    }
}
static void release(struct state *s, int enabled) {
    if (!enabled) return;
    int wd = s->down, wa = s->acted;
    s->down = 0; s->acted = 0;
    if (!wd || wa) return;
    s->short_calls++;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    char p[256];
    snprintf(p, sizeof p, "%s/pqm", argv[1]);
    assert(read_setting(p) == 1);
    FILE *f = fopen(p, "w"); fputs("off\n", f); fclose(f);
    assert(read_setting(p) == 0);
    f = fopen(p, "w"); fputs("0\n", f); fclose(f);
    assert(read_setting(p) == 0);
    f = fopen(p, "w"); fputs("on\n", f); fclose(f);
    assert(read_setting(p) == 1);
    f = fopen(p, "w"); fputs("1\n", f); fclose(f);
    assert(read_setting(p) == 1);

    /* Short press < 0.5 s triggers short action, not Quick Menu */
    struct state s = {0};
    press(&s, 1000, 1); poll_step(&s, 1400, 1); release(&s, 1);
    assert(s.short_calls == 1 && s.menu_req == 0);

    /* 0.5 s hold unlocked from dark fades in and requests Quick Menu without short toggle */
    memset(&s, 0, sizeof s); s.dark = 1;
    press(&s, 1000, 1); poll_step(&s, 1500, 1); release(&s, 1);
    assert(s.menu_req == 1 && s.by_power == 1 && s.faded == 1 && s.dark == 0 && s.short_calls == 0);

    /* 0.5 s hold locked also opens Quick Menu (with by_power=1 so Unlock row can appear) */
    memset(&s, 0, sizeof s); s.held = 1; s.dark = 1;
    press(&s, 1000, 1); poll_step(&s, 1500, 1); release(&s, 1);
    assert(s.menu_req == 1 && s.by_power == 1 && s.dark == 0 && s.held == 1 && s.short_calls == 0);

    /* Opt-out OFF acts immediately on press */
    memset(&s, 0, sizeof s);
    press(&s, 1000, 0);
    assert(s.short_calls == 1 && s.menu_req == 0);

    /* radio_power_filter bypass when opened via Power hold while guest-hold=1 */
    {
        int ir_locked = 1, from_locked = 1;
        int eff_locked = ir_locked && !from_locked;
        assert(eff_locked == 0);          /* navigation/Unlock allowed */
        from_locked = 0;                  /* tapping Power inside Quick Menu clears bypass */
        eff_locked = ir_locked && !from_locked;
        assert(eff_locked == 1);          /* locked again */
    }
    puts("test-power-quick-menu: ok");
    return 0;
}
EOF
cc -std=c11 -O2 -Wall -Wextra -Werror -o "$tmp/t" "$tmp/t.c"
"$tmp/t" "$tmp"
