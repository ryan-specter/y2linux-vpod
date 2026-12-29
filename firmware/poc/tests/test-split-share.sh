#!/bin/sh
# How iridium-split divides a card: the Linux side keeps 2 GB on cards up to 32 GB, 4 GB
# above that, 8 GB from 128 GB on, never more than half, and never more than it has on a card
# that is split already. "min" gives Linux exactly that minimum. Runs the tool's own
# functions on numbers; no card and no image.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
die() { echo "FAIL: $*" >&2; exit 1; }
MIN_SIDE=1048576 ALIGN=8192 L_START=8192 HEAD=32768 MAX_VPOD=$((0xFFFFFFFF - HEAD))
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
expect 244000 95 12200        # 256 GB: the choice stands
expect 122000 90 12200        # 128 GB
expect 122000 95 8192
expect  59600 90 5960         # 64 GB
expect  59600 95 4096
expect  29800 90 2980         # 32 GB
expect  29800 95 2048
expect  14900 90 2048         # 16 GB
expect   7600 90 2048         # 8 GB
expect   3700 90 1850         # smaller than the set-up takes: half
L_SIZE=$((3000 * 2048))       # split earlier, with 3000 MB for Linux
expect  59600 95 3000
expect  59600 50 29800
unset L_SIZE 2>/dev/null || :
# min: single-firmware packages give Linux exactly linux_min and the rest to the vPod.
expect 244000 min 8192
expect 3814697 95 1717561    # 4 TB: vPod side is capped at 2 TiB; the rest goes to Linux
expect 3814697 min 1717561
expect 7629395 95 5532259    # 8 TB: same 2 TiB cap
expect 7629395 min 5532259
expect 122000 min 8192
expect  59600 min 4096
expect  29800 min 2048
expect  14900 min 2048
expect   7600 min 2048
expect   3700 min 1850
echo "test-split-share: PASS"
