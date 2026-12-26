#!/bin/sh
# How iridium-split divides a card: the Linux side keeps 8 GB, 4 GB on a 16 GB card, 2 GB up
# to 8 GB, never more than half of a smaller card, and never more than it has on a card that
# is split already. Runs the tool's own functions on numbers; no card and no image.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
die() { echo "FAIL: $*" >&2; exit 1; }
MIN_SIDE=1048576 ALIGN=8192 L_START=8192
unset IRIDIUM_SPLIT_MIN_SIDE L_SIZE 2>/dev/null || :
eval "$(sed -n '/^linux_min()/,/^}/p; /^boundary()/,/^}/p' "$here/../iridium-split")"

# expect CARD_MB PERCENT LINUX_MB: what the Linux side of a card gets.
expect() {
    END=$(($1 * 2048 / ALIGN * ALIGN))
    nb=$(boundary "$2")
    got=$(((nb - L_START) / 2048))
    [ $((got - $3)) -ge -8 ] && [ $((got - $3)) -le 8 ] || die "$1 MB card, iPod $2 %: Linux $got MB, expected $3"
    [ $((nb % ALIGN)) = 0 ] || die "$1 MB card: the boundary is not aligned"
}
expect 122000 90 12200        # 128 GB: the choice stands
expect 122000 95 8192
expect  59600 90 8192         # 64 GB
expect  59600 80 11920
expect  29800 90 8192         # 32 GB
expect  29800 50 14900
expect  14900 90 4096         # 16 GB
expect   7600 90 2048         # 8 GB
expect   3700 90 1850         # 4 GB: half
L_SIZE=$((6000 * 2048))       # split earlier, with 6000 MB for Linux
expect  59600 95 6000
expect  59600 50 29800
echo "test-split-share: PASS"
