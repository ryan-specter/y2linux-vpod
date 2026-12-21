#!/bin/sh
# test-iridium-240p: every Iridium screen is drawn at 320x240 and presented
# through the shared guest scaler (upscale, sharpen, contrast). Headless:
# renders the selector, Settings, drive page, onboarding, progress, boot
# splash, Quick Menu, Wi-Fi, Bluetooth, YouTube Music and its character row.
# Set RENDER_OUT=DIR to keep the 480x360 PPM frames.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
mkdir -p /data/iridium /data/podium

# --- conduit screens (selector, Settings, drive, onboarding, progress) ----
cat > "$tmp/render.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <sys/stat.h>

static void dump(struct panel *p, const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6 480 360 255\n");
    const uint32_t *px = (const uint32_t *)p->mem;
    for (int i = 0; i < 480 * 360; i++) {
        uint32_t v = px[i];
        fputc((int)(v >> 16 & 0xff), f);
        fputc((int)(v >> 8 & 0xff), f);
        fputc((int)(v & 0xff), f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argv[1];
    struct panel p;
    memset(&p, 0, sizeof p);
    p.fd = -1;
    p.width = 480; p.height = 360; p.bpp = 32; p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    if (!p.mem || ui_open(&p) < 0)
        return 1;
    setenv("IRIDIUM_UPSCALE", "1", 1);
    setenv("IRIDIUM_ENHANCE", "1", 1);
    system_add("iPod", "Classic", "ipod");
    system_add("Rockbox", "Player", "rockbox");
    system_add("Linux", "Desktop", "linux");
    snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", "Iridium");
    struct menu m;
    menu_build(&m, SCREEN_HOME, 0);
    menu_render(&p, &m, 0, -1, 0);
    dump(&p, dir, "conduit-home");
    menu_build(&m, SCREEN_SETTINGS, 0);
    menu_render(&p, &m, 5, -1, 0);
    dump(&p, dir, "conduit-settings");
    menu_build(&m, SCREEN_DRIVE, 0);
    menu_render(&p, &m, 1, -1, 0);
    dump(&p, dir, "conduit-drive");
    static const struct ui_hint hints[] = {{UG_OK, "Set up"}, {UG_BACK, "Not now"}};
    message_render_hints(&p, "Set up microSD card",
        "Set up this card for your iPod and music. Next: your name, the player name, "
        "Mac or Windows/Linux format, how much space the vPod gets, then a restart "
        "to prepare the card and Wi-Fi setup.", hints, 2);
    dump(&p, dir, "conduit-onboarding");
    /* The SSH login page in the tool's own format (one item per line), with a
     * made-up password. */
    message_render(&p, "SSH access",
        "User: root\nPassword: SAMPLE7PASS\nWi-Fi: 192.168.1.197\nUSB: 10.42.0.1\n"
        "Off while the iPod runs: Settings > Wi-Fi SSH in iPod.\n");
    dump(&p, dir, "conduit-ssh");
    progress_render(&p, "Preparing card", "Formatting the card...", 45, 0);
    dump(&p, dir, "conduit-progress");
    setenv("IRIDIUM_UPSCALE", "0", 1);
    menu_build(&m, SCREEN_HOME, 0);
    menu_render(&p, &m, 0, -1, 0);
    dump(&p, dir, "conduit-home-upscale-off");
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -o "$tmp/render" "$tmp/render.c" -lm -lpthread || fail "conduit render harness does not build"
mkdir -p "$tmp/conduit"
IRIDIUM_STATE_DIR="$tmp/state" IRIDIUM_THEME=light "$tmp/render" "$tmp/conduit"

# --- boot splash (Apple logo on grey gradient, 320x240 -> shared scaler) ---
cat > "$tmp/boot.c" <<'EOF'
#include "iridium-osos.h"
#include "iridium-boot-render.h"
#include "iridium-scaler.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    (void)argc;
    static struct surface s;
    static uint32_t src[IR_UI_W * IR_UI_H];
    static uint32_t out[480 * 360];
    ir_boot_render_240p(src, IR_UI_W, IR_UI_H, IR_UI_W);
    struct ir_scale_out o = { out, 480, 360, 480 * 4 };
    ir_present_240p(&o, src, &s, 1, 1);
    char path[512];
    snprintf(path, sizeof path, "%s/boot.ppm", argv[1]);
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    fprintf(f, "P6 480 360 255\n");
    for (int i = 0; i < 480 * 360; i++) {
        uint32_t v = out[i];
        fputc((int)(v >> 16 & 0xff), f); fputc((int)(v >> 8 & 0xff), f); fputc((int)(v & 0xff), f);
    }
    fclose(f);
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -I"$poc" -o "$tmp/boot" "$tmp/boot.c" -lm -lpthread ||
    fail "boot render harness does not build"
IRIDIUM_UPSCALE=1 IRIDIUM_ENHANCE=1 "$tmp/boot" "$tmp/conduit" || fail "boot render failed"

# --- podium-radio: Quick Menu, Wi-Fi, Bluetooth, onboarding Wi-Fi step ------
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$poc" \
    -o "$tmp/podium-radio" "$poc/podium-radio.c" -lm -lpthread ||
    fail "podium-radio does not build on the host"
cat > "$tmp/ctl" <<'STUB'
#!/bin/sh
case "$1" in
acc-state) printf 'mic\toff\nfm\toff\nfreq\t98500\nmic_available\t1\nfm_available\t1\n' ;;
usb-state) printf 'ok\tcomputer\tipod\tipod\t0\n' ;;
route) printf 'speaker\n' ;;
wireless-state) printf '' ;;
wireless-cached) printf '' ;;
bt-state) printf 'power\ton\n' ;;
bt-list) printf '11:22:33:44:55:66\tCP\taudio\tAirPods Pro\nAA:BB:CC:DD:EE:FF\tP\taudio\tBose QC\n' ;;
wifi-state) printf 'COMPLETED\tHome Wi-Fi\t192.168.1.42\n' ;;
wifi-saved) printf '0\tHome Wi-Fi\n' ;;
wifi-scan) printf '0\tAA\t0\tNeighbour\n1\tBB\t1\tHome Wi-Fi\n' ;;
upscale|enhance)
    if [ $# -ge 2 ]; then echo "$2"; else echo on; fi ;;
*) printf 'ok\n' ;;
esac
STUB
chmod 755 "$tmp/ctl"
radio_run() {    # radio_run SUITE ARGS... (keys in RADIO_KEYS)
    rm -rf "$tmp/$1"; mkdir -p "$tmp/$1"
    PODIUM_RADIO_TEST="$tmp/$1" PODIUM_RADIO_CTL="$tmp/ctl" \
    PODIUM_RADIO_KEYS="${RADIO_KEYS:-b}" IRIDIUM_STATE_DIR="$tmp/state" \
    IRIDIUM_UPSCALE=1 IRIDIUM_ENHANCE=1 IRIDIUM_THEME=light \
        "$tmp/podium-radio" "$@" >/dev/null 2>&1 || true
}
RADIO_KEYS=b radio_run quick
RADIO_KEYS=b radio_run wifi wifi
RADIO_KEYS=b radio_run bluetooth bluetooth
RADIO_KEYS=b radio_run wifi-setup wifi-setup

# --- iridium-youtube: YouTube Music home and song-search character row ------
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$poc" \
    -o "$tmp/iridium-youtube" "$poc/iridium-youtube.c" -lm -lpthread ||
    fail "iridium-youtube does not build on the host"
cat > "$tmp/ytctl" <<'STUB'
#!/bin/sh
case "$1" in
auth-state) printf 'signed_out\t0\n' ;;
auth-begin) printf 'code\tABCD-EFGH\thttps://www.google.com/device\t1\n' ;;
auth-poll)  printf 'error\texpired\n' ;;
*)          printf 'ok\n' ;;
esac
STUB
chmod 755 "$tmp/ytctl"
mkdir -p "$tmp/youtube"
IRIDIUM_YT_TEST="$tmp/youtube" IRIDIUM_YT_KEYS="dspppb" \
IRIDIUM_YT_CTL="$tmp/ytctl" IRIDIUM_STATE_DIR="$tmp/state" \
IRIDIUM_UPSCALE=1 IRIDIUM_ENHANCE=1 IRIDIUM_THEME=light \
    "$tmp/iridium-youtube" >/dev/null 2>&1 || fail "iridium-youtube render failed"

# --- checks -----------------------------------------------------------------
frames=0
for f in "$tmp"/conduit/*.ppm "$tmp"/quick/*.ppm "$tmp"/wifi/*.ppm \
         "$tmp"/bluetooth/*.ppm "$tmp"/wifi-setup/*.ppm "$tmp"/youtube/*.ppm; do
    [ -e "$f" ] || continue
    head -c 15 "$f" | grep -q 'P6 480 360 255' || fail "$f is not 480x360 PPM"
    python3 - "$f" <<'PY' || exit 1
import sys
d = open(sys.argv[1], 'rb').read().split(b'\n', 1)[1]
if len(set(d[i:i+3] for i in range(0, len(d), 3))) < 8:
    sys.exit('frame is blank: ' + sys.argv[1])
PY
    frames=$((frames + 1))
done
[ -s "$tmp/conduit/boot.ppm" ] || fail "no boot splash frame"
[ -s "$tmp/conduit/conduit-home.ppm" ] || fail "no selector frame"
[ -s "$tmp/quick/000.ppm" ] || fail "no Quick Menu frame"
[ -s "$tmp/wifi/000.ppm" ] || fail "no Wi-Fi frame"
[ -s "$tmp/bluetooth/001.ppm" ] || fail "no Bluetooth list frame"
[ -s "$tmp/youtube/000.ppm" ] || fail "no YouTube Music home frame"
# Frames: 000-001 YouTube Music list (selection move), 002 abc, 003 ABC,
# 004 123, 005 symbols, 006 list after cancel.
for i in 002 003 004 005; do
    [ -s "$tmp/youtube/$i.ppm" ] || fail "no character-set frame $i"
done
# Every character set (abc, ABC, 123, symbols) must redraw differently.
python3 - "$tmp/youtube/002.ppm" "$tmp/youtube/003.ppm" \
         "$tmp/youtube/004.ppm" "$tmp/youtube/005.ppm" <<'PY' || fail "character sets do not differ"
import sys
seen = set()
for path in sys.argv[1:]:
    raw = open(path, 'rb').read()
    if raw in seen:
        sys.exit('duplicate character-set frame: ' + path)
    seen.add(raw)
PY

# 240p native (upscale off) must keep a 320x240 centre and black borders.
python3 - "$tmp/conduit/conduit-home-upscale-off.ppm" <<'PY' || fail "upscale-off frame is not native 320x240 centred"
import sys
w, h = 480, 360
raw = open(sys.argv[1], 'rb').read().split(b'\n', 1)[1]
def px(x, y):
    i = (y * w + x) * 3
    return raw[i], raw[i+1], raw[i+2]
for x, y in ((10, 10), (470, 10), (10, 350), (470, 350), (100, 180), (420, 180)):
    if px(x, y) != (0, 0, 0):
        sys.exit(f'border pixel {x},{y} is not black: {px(x,y)}')
if px(240, 180) == (0, 0, 0):
    sys.exit('centre pixel is black')
PY

if [ -n "${RENDER_OUT:-}" ]; then
    for suite in conduit quick wifi bluetooth wifi-setup youtube; do
        mkdir -p "$RENDER_OUT/$suite"
        cp "$tmp/$suite"/*.ppm "$RENDER_OUT/$suite"/ 2>/dev/null || true
    done
fi
echo "test-iridium-240p: PASS ($frames frames, 320x240 through shared scaler)"
