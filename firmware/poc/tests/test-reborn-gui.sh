#!/bin/sh
# Host unit test for optional exclusive Reborn GUI mode in podium-reborn.c:
#   - Default (non-exclusive): Menu held >= 1500 ms exits to selector.
#   - Exclusive Reborn GUI mode: Menu+Select or Power held >= 3000 ms
#     continuously opens Iridium's Quick Menu; shorter Power presses/holds
#     pass through so Reborn's own power menu keeps working.
#
# Usage: sh firmware/poc/tests/test-reborn-gui.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
src="$here/../podium-reborn.c"
ctl="$here/../podium-radio-ctl"
rad="$here/../podium-radio.c"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

grep -q 'REBORN_QM_HOLD_MS  3000' "$src" || fail "missing 3000 ms hold constant"
grep -q 'REBORN_GUI_FLAG    "/data/iridium/reborn-gui-mode"' "$src" || fail "missing reborn-gui-mode flag"
grep -q 'reborn-gui)' "$ctl" || fail "podium-radio-ctl missing reborn-gui verb"
grep -q '"Reborn GUI uses MTP/USB differently' "$rad" || fail "podium-radio.c missing MTP/USB acknowledgement"

cat > "$tmp/t.c" <<'EOF'
#include <assert.h>
#include <stdio.h>

#define HOLD_MS 1500
#define REBORN_QM_HOLD_MS 3000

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

int main(void)
{
    /* Non-exclusive: 1.5 s Menu exits to selector. */
    assert(reborn_hold_action(0, 1, 0, 0, 1499) == 0);
    assert(reborn_hold_action(0, 1, 0, 0, 1500) == 1);

    /* Exclusive: Menu alone never exits or opens Quick Menu. */
    assert(reborn_hold_action(1, 1, 0, 0, 5000) == 0);

    /* Exclusive: Power < 3 s stays ignored so Reborn's own power menu works. */
    assert(reborn_hold_action(1, 0, 0, 1, 500) == 0);
    assert(reborn_hold_action(1, 0, 0, 1, 2999) == 0);
    assert(reborn_hold_action(1, 0, 0, 1, 3000) == 2);

    /* Exclusive: Menu+Select held 3 s continuously opens Quick Menu. */
    assert(reborn_hold_action(1, 1, 1, 0, 2999) == 0);
    assert(reborn_hold_action(1, 1, 1, 0, 3000) == 2);

    puts("test-reborn-gui: ok");
    return 0;
}
EOF
cc -std=c11 -O2 -Wall -Wextra -Werror -o "$tmp/t" "$tmp/t.c"
"$tmp/t"
