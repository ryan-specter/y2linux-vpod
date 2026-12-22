#!/bin/sh
# test-iridium-240p: every Iridium screen is drawn at 320x240 and presented
# through the shared guest scaler (upscale, sharpen, contrast). Headless:
# renders the selector, Settings, drive page, onboarding, progress, boot
# splash, Quick Menu, Wi-Fi, Bluetooth, YouTube Music and its character row,
# and the Remote VNC control screen in Light and Dark.
# Set RENDER_OUT=DIR to keep the PPM frames.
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

/* The art tile is composited through its alpha mask on the production
 * two-pane layout (320x240, pane x=213..319, y=20..239): alpha 0 pixels
 * (stray white at tile (1,1)/(76,1) and grey at left edge row 78) leave the
 * sky unchanged, opaque pixels cover it, and partial alpha blends in both
 * the Light and Dark themes. */
static int pane_check(int dark)
{
    static uint32_t sky[320 * 240], tile[320 * 240];
    const int x0 = 213, y0 = 20, pw = 107, ph = 220;
    memset(sky, 0, sizeof sky);
    memset(tile, 0, sizeof tile);
    ir_osos_pane(sky, 320, 240, x0, y0, pw, ph, IR_ICON_NONE, dark);
    ir_osos_pane(tile, 320, 240, x0, y0, pw, ph, IR_ICON_RADIO, dark);
    int ix0 = x0 + (pw - IR_OSOS_ICON_W) / 2, iy0 = y0 + ph / 5;
    if (iy0 + IR_OSOS_ICON_H > y0 + ph - 46)
        iy0 = y0 + ph - 46 - IR_OSOS_ICON_H;
    if (iy0 < y0 + 8)
        iy0 = y0 + 8;
    static const int zero[][2] = {{1, 1}, {76, 1}, {0, 78}, {1, 78}, {2, 78}};
    for (unsigned k = 0; k < sizeof zero / sizeof zero[0]; k++) {
        int x = ix0 + zero[k][0], y = iy0 + zero[k][1];
        if (sky[y * 320 + x] != tile[y * 320 + x])
            return 0;
    }
    if (sky[(iy0 + 15) * 320 + ix0 + 10] == tile[(iy0 + 15) * 320 + ix0 + 10])
        return 0;
    /* Tile (3,0) has alpha 21: straight alpha blend of its RGB over the sky. */
    int i = 3;
    uint32_t rgb = ir_osos_rgb565(IR_OSOS_PANEL[i]);
    if (dark) {
        unsigned r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
        rgb = ((r * 45 / 100) << 16) | ((g * 45 / 100) << 8) | (b * 45 / 100);
    }
    uint32_t s = sky[iy0 * 320 + ix0 + 3], got = tile[iy0 * 320 + ix0 + 3], want = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        unsigned da = (s >> sh) & 255, sb = (rgb >> sh) & 255;
        want |= ((da * (255 - IR_OSOS_PANEL_A[i]) + sb * IR_OSOS_PANEL_A[i] + 127) / 255) << sh;
    }
    return got == want && got != s;
}

static int check_tile_alpha(void)
{
    return pane_check(0) && pane_check(1);
}

/* The selector's chevron: 9 rows, two pixels wide, one pixel right each row.
 * The picked row is "vPod Drive" (4th row, unselected in this frame). */
static int check_selector_chevron(void)
{
    int x0 = 300, cy = 146;
    for (int y = 139; y <= 153; y++) {
        for (int x = 296; x <= 308; x++) {
            int want = 0;
            for (int i = 0; i <= 4; i++)
                if ((y == cy - 4 + i || y == cy + 4 - i) &&
                    (x == x0 + i || x == x0 + i + 1))
                    want = 1;
            uint32_t c = ui.back[y * ui.w + x];
            if (want ? c != UI_INK_SOFT : c != UI_GROUND)
                return 0;
        }
    }
    return 1;
}

/* First-use copy: a short purpose line and short step lines, not a paragraph. */
static int check_setup_copy(void)
{
    int words = 0, lines = 1, inword = 0;
    for (const char *p = CARD_SETUP_TEXT; *p; p++) {
        if (*p == '\n') { lines++; inword = 0; }
        else if (*p == ' ' || *p == '-') inword = 0;
        else if (!inword) { words++; inword = 1; }
    }
    return words <= 30 && lines >= 5;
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
    if (!check_tile_alpha()) {
        fprintf(stderr, "FAIL: art tile is drawn without its alpha mask\n");
        return 1;
    }
    if (!check_setup_copy()) {
        fprintf(stderr, "FAIL: onboarding copy is not short lines\n");
        return 1;
    }
    system_add("iPod", "Classic", "ipod");
    system_add("Rockbox", "Player", "rockbox");
    system_add("Linux", "Desktop", "linux");
    snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", "Iridium");
    struct menu m;
    menu_build(&m, SCREEN_HOME, 0);
    menu_render(&p, &m, 0, -1, 0);
    if (!check_selector_chevron()) {
        fprintf(stderr, "FAIL: selector chevron is not the clean 9-row glyph\n");
        return 1;
    }
    dump(&p, dir, "conduit-home");
    menu_build(&m, SCREEN_SETTINGS, 0);
    menu_render(&p, &m, 5, -1, 0);
    dump(&p, dir, "conduit-settings");
    menu_build(&m, SCREEN_DRIVE, 0);
    menu_render(&p, &m, 1, -1, 0);
    dump(&p, dir, "conduit-drive");
    static const struct ui_hint hints[] = {{UG_OK, "Set up"}, {UG_BACK, "Not now"}};
    message_render_hints(&p, "Set up microSD card", CARD_SETUP_TEXT, hints, 2);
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

# --- iridium-panel: Remote VNC control screen (Light and Dark, 320x240 and
# through the shared scaler at 480x360) ---
cat > "$tmp/panel.c" <<'EOF'
#define main iridium_panel_main
#include "iridium-panel.c"
#undef main
#include <sys/stat.h>

static void dump_rgb(const char *dir, const char *name, const uint32_t *px, int w, int h)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        uint32_t v = px[i];
        fputc((int)(v >> 16 & 0xff), f);
        fputc((int)(v >> 8 & 0xff), f);
        fputc((int)(v & 0xff), f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *out480 = argv[1], *out320 = argv[2];
    setenv("IRIDIUM_UPSCALE", "1", 1);
    setenv("IRIDIUM_ENHANCE", "1", 1);
    static struct panel p;
    memset(&p, 0, sizeof p);
    p.fd = -1;
    p.w = 480; p.h = 360; p.stride = 480;
    static uint32_t out[480 * 360];
    p.px = out;                    /* memory panel: panel_present scales into out */
    struct vnc_info vi;
    collect_vnc_info(&vi, 1);      /* sample state: connected, 192.168.1.245 */
    for (int dark = 0; dark < 2; dark++) {
        setenv("IRIDIUM_THEME", dark ? "dark" : "light", 1);
        iridium_theme_invalidate();
        render_watch_frame(&p, &vi, 0, 68, 2000, 1000);
        dump_rgb(out320, dark ? "dark" : "light", p.back, IR_UI_W, IR_UI_H);
        memset(out, 0, sizeof out);
        panel_present(&p);
        dump_rgb(out480, dark ? "dark" : "light", out, 480, 360);
        render_msg_frame(&p, "Switching to local screen");
        dump_rgb(out320, dark ? "msg-dark" : "msg-light", p.back, IR_UI_W, IR_UI_H);
    }
    /* Long password, full-width IP and the bottom row selected: the text
     * clipper must cut cleanly and never recurse or hang. */
    setenv("IRIDIUM_THEME", "light", 1);
    iridium_theme_invalidate();
    struct vnc_info wide = vi;
    snprintf(wide.pass, sizeof wide.pass, "%s", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");
    snprintf(wide.ip, sizeof wide.ip, "%s", "255.255.255.255");
    render_watch_frame(&p, &wide, 3, 100, 2000, 1000);
    dump_rgb(out320, "wide", p.back, IR_UI_W, IR_UI_H);
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -I"$poc" -I"$poc/../runner" \
    -o "$tmp/panel-render" "$tmp/panel.c" -lm -lpthread || fail "iridium-panel render harness does not build"
mkdir -p "$tmp/panel" "$tmp/panel-320"
IRIDIUM_STATE_DIR="$tmp/state" "$tmp/panel-render" "$tmp/panel" "$tmp/panel-320"

# The shipped tool itself builds clean and --preview still emits 480x360 BGRA.
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$poc" -I"$poc/../runner" \
    -o "$tmp/iridium-panel" "$poc/iridium-panel.c" -lm -lpthread ||
    fail "iridium-panel does not build on the host"
IRIDIUM_STATE_DIR="$tmp/state" IRIDIUM_THEME=light \
    "$tmp/iridium-panel" --preview "$tmp/panel-preview.bin" || fail "iridium-panel --preview failed"
[ "$(wc -c < "$tmp/panel-preview.bin")" -eq $((480 * 360 * 4)) ] ||
    fail "iridium-panel --preview is not a 480x360 BGRA frame"
python3 - "$tmp/panel-preview.bin" "$tmp/panel/light.ppm" <<'PY' || fail "iridium-panel --preview differs from the panel_present() Light 480 frame"
import sys
prev = open(sys.argv[1], 'rb').read()
raw = open(sys.argv[2], 'rb').read().split(b'\n', 1)[1]
want = bytearray()
for i in range(0, len(raw), 3):        # XRGB word little-endian: B, G, R, 0
    want += bytes((raw[i + 2], raw[i + 1], raw[i], 0))
if len(prev) != len(want):
    sys.exit('size differs')
if prev != bytes(want):
    for i in range(0, len(prev), 4):
        if prev[i:i + 4] != want[i:i + 4]:
            sys.exit(f'pixel {i // 4} differs: preview {tuple(prev[i:i+4])} frame {tuple(want[i:i+4])}')
PY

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
         "$tmp"/bluetooth/*.ppm "$tmp"/wifi-setup/*.ppm "$tmp"/youtube/*.ppm \
         "$tmp"/panel/*.ppm; do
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
[ -s "$tmp/panel/light.ppm" ] || fail "no iridium-panel Light 480 frame"
[ -s "$tmp/panel/dark.ppm" ] || fail "no iridium-panel Dark 480 frame"
for f in light dark msg-light msg-dark wide; do
    [ -s "$tmp/panel-320/$f.ppm" ] || fail "no iridium-panel 320x240 frame $f"
done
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

# Art tiles (Quick Menu, Wi-Fi, Bluetooth, YouTube Music): the tile's alpha 0
# pixels hold stray white (top corners) and grey (left edge, row 78) in the
# OSOS asset; composited through the mask they leave the sky untouched.
python3 - "$tmp/quick/000.ppm" "$tmp/wifi/000.ppm" \
         "$tmp/bluetooth/001.ppm" "$tmp/youtube/000.ppm" <<'PY' || fail "art tile alpha edge is visible"
import sys
for path in sys.argv[1:]:
    raw = open(path, 'rb').read().split(b'\n', 1)[1]
    def px(x, y):
        i = (y * 480 + x) * 3
        return raw[i], raw[i + 1], raw[i + 2]
    # Top corners of the 78x121 tile: no near-white speck.
    for x0, y0 in ((336, 94), (447, 94)):
        for y in range(y0, y0 + 11):
            for x in range(x0, x0 + 11):
                if max(px(x, y)) > 210:
                    sys.exit(f'{path}: bright tile corner at {x},{y}: {px(x,y)}')
    # Left edge at the tile's score line: matches the sky beside it.
    sky = px(336, 213)
    for x in (340, 341, 342):
        if max(abs(a - b) for a, b in zip(px(x, 213), sky)) > 6:
            sys.exit(f'{path}: grey sliver on the tile edge at {x},213: {px(x,213)} vs {sky}')
PY

# Row chevrons are the selector's clean glyph: 9 rows, 2 px wide, one pixel
# right per row (rendered 1.5x -> about 9 px wide). A two-pixel step renders
# about 15 px wide and reads as a stippled diagonal.
python3 - "$tmp/quick/000.ppm" "$tmp/conduit/conduit-home.ppm" <<'PY' || fail "row chevron is not the clean selector glyph"
import sys
def chevron(path, x0, y0, x1, y1):
    raw = open(path, 'rb').read().split(b'\n', 1)[1]
    pts = []
    for y in range(y0, y1):
        for x in range(x0, x1):
            i = (y * 480 + x) * 3
            if raw[i] + raw[i + 1] + raw[i + 2] < 450:
                pts.append((x, y))
    if not pts:
        raise SystemExit(f'{path}: no chevron found in crop')
    w = max(p[0] for p in pts) - min(p[0] for p in pts) + 1
    h = max(p[1] for p in pts) - min(p[1] for p in pts) + 1
    return w, h
qw, qh = chevron(sys.argv[1], 282, 160, 306, 200)      # Quick Menu, Bluetooth row
sw, sh = chevron(sys.argv[2], 444, 205, 466, 232)      # selector, vPod Drive row
if not 6 <= qw <= 11 or not 12 <= qh <= 16:
    raise SystemExit(f'Quick Menu chevron is {qw}x{qh}, not the clean 9 px glyph')
if not 6 <= sw <= 11 or not 12 <= sh <= 16:
    raise SystemExit(f'selector chevron is {sw}x{sh}, not the clean 9 px glyph')
if abs(qw - sw) > 2:
    raise SystemExit(f'Quick Menu chevron width {qw} differs from selector {sw}')
PY

# iridium-panel Remote VNC screen: 320x240 Light/Dark frames use the shared
# theme, OSOS title bar, selection bar and 9-row chevron; the 480x360 frames
# come from panel_present() through the shared scaler (scaled past 320x240,
# black inset border).
python3 - "$tmp/panel-320/light.ppm" "$tmp/panel-320/dark.ppm" \
         "$tmp/panel-320/msg-light.ppm" "$tmp/panel-320/msg-dark.ppm" \
         "$tmp/panel-320/wide.ppm" \
         "$tmp/panel/light.ppm" "$tmp/panel/dark.ppm" <<'PY' || fail "iridium-panel 240p screen checks failed"
import sys

def load(path, exp_w, exp_h):
    raw = open(path, 'rb').read()
    head, body = raw.split(b'\n', 1)
    if head != f'P6 {exp_w} {exp_h} 255'.encode():
        sys.exit(f'{path}: bad header {head!r}')
    if len(body) != exp_w * exp_h * 3:
        sys.exit(f'{path}: bad size')
    return body

def px(body, w, x, y):
    i = (y * w + x) * 3
    return body[i], body[i + 1], body[i + 2]

light, dark, mlight, mdark, wide, s_light, s_dark = sys.argv[1:8]
lb = load(light, 320, 240)
db = load(dark, 320, 240)
mlb = load(mlight, 320, 240)
mdb = load(mdark, 320, 240)
wb = load(wide, 320, 240)
slb = load(s_light, 480, 360)
sdb = load(s_dark, 480, 360)

# Theme ground in both themes (below the rows, left of the volume bar).
if px(lb, 320, 4, 190) != (255, 255, 255):
    sys.exit(f'light ground is {px(lb, 320, 4, 190)}')
if px(db, 320, 4, 190) != (24, 24, 24):
    sys.exit(f'dark ground is {px(db, 320, 4, 190)}')
if px(mlb, 320, 4, 190) != (255, 255, 255) or px(mdb, 320, 4, 190) != (24, 24, 24):
    sys.exit('iridium-panel msg frame is not themed')

# Selected row 0 (y=62..89) carries the blue selection bar; the OSOS title
# bar (y=0..19) is the real StatusBarWhite bitmap, not the flat ground.
for body, ground, name in ((lb, (255, 255, 255), 'light'), (db, (24, 24, 24), 'dark')):
    r, g, b = px(body, 320, 4, 75)
    if not (b > r + 40 and b > g):
        sys.exit(f'{name}: selected row is not the theme selection bar: {(r, g, b)}')
    if px(body, 320, 4, 6) == ground:
        sys.exit(f'{name}: OSOS title bar is missing')

# Row 1 chevron is the shared 9-row OSOS glyph: 9 rows, 2 px wide, one pixel
# right per row. Row 1 is unselected, so it is drawn in ink_soft on ground.
def check_chevron(body, dark):
    x0, cy = 320 - 12 - 8, 62 + 28 + 14
    dim = (0xB0, 0xB0, 0xB0) if dark else (0x3F, 0x3F, 0x3F)
    ground = (24, 24, 24) if dark else (255, 255, 255)
    for y in range(cy - 5, cy + 6):
        for x in range(x0 - 2, x0 + 10):
            want = 0
            for i in range(5):
                if (y == cy - 4 + i or y == cy + 4 - i) and (x == x0 + i or x == x0 + i + 1):
                    want = 1
            c = px(body, 320, x, y)
            if want and c != dim:
                sys.exit(f'chevron pixel {x},{y} is {c}, want {dim}')
            if not want and c != ground:
                sys.exit(f'chevron background {x},{y} is {c}, want {ground}')

check_chevron(lb, False)
check_chevron(db, True)

# Long values: the frame still renders themed, the bottom row 3 (y=62+3*28)
# is the selected blue row, and the clipped password line keeps its ground.
if px(wb, 320, 4, 190) != (255, 255, 255):
    sys.exit(f'wide frame ground is {px(wb, 320, 4, 190)}')
r, g, b = px(wb, 320, 4, 62 + 3 * 28 + 14)
if not (b > r + 40 and b > g):
    sys.exit(f'wide frame row 3 is not selected: {(r, g, b)}')
for y in range(20, 60):
    for x in range(0, 12):
        if px(wb, 320, x, y) != (255, 255, 255):
            sys.exit(f'wide frame text leaks into the left margin at {x},{y}: {px(wb, 320, x, y)}')
# The VNC address label on line 1 stays visible beside the clipped password.
if all(px(wb, 320, x, y) == (255, 255, 255) for y in range(24, 40) for x in range(12, 100)):
    sys.exit('wide frame: VNC address label is missing')
# The clipped password ends with an ellipsis inside the right margin.
if any(px(wb, 320, x, y) != (255, 255, 255) for y in range(24, 40) for x in range(308, 320)):
    sys.exit('wide frame: password text reaches the right edge')

# Volume bar (x 204..307, y 184..195): Light uses the White OSOS slice on
# the paper ground; Dark uses the real Black OSOS slice, whose alpha edges
# have no opaque white matte. The filled part is the blue glossy thumb.
if min(px(lb, 320, 204, 190)) < 220:
    sys.exit(f'light bar left cap is {px(lb, 320, 204, 190)}, expected the White bar edge')
if max(px(db, 320, 204, 190)) > 120:
    sys.exit(f'dark bar left cap is {px(db, 320, 204, 190)}, expected the Black bar edge on dark ground')
for body, name in ((lb, 'light'), (db, 'dark')):
    r, g, b = px(body, 320, 250, 190)
    if not (b > r + 40 and b > g):
        sys.exit(f'{name}: bar fill is not blue: {(r, g, b)}')
for y in range(184, 196):
    for x in range(204, 308):
        if min(px(db, 320, x, y)) >= 200:
            sys.exit(f'dark bar has a bright gap at {x},{y}: {px(db, 320, x, y)}')

# 480x360 frames come from panel_present(): pixel (420,270) maps past the
# native 320x240 area (white ground in Light, ~17 dark ground in Dark), and
# (0,0) is the black inset border of the shared Catmull-Rom scaler.
for body, dark, name in ((slb, False, 'light'), (sdb, True, 'dark')):
    if px(body, 480, 0, 0) != (0, 0, 0):
        sys.exit(f'{name}: scaled frame corner is not the black inset border')
    r, g, b = px(body, 480, 420, 270)
    if dark:
        if not (10 <= r <= 35 and abs(r - g) <= 2 and abs(r - b) <= 2):
            sys.exit(f'{name}: scaled dark ground is {(r, g, b)}, expected the scaled theme ground')
    elif min(r, g, b) < 245:
        sys.exit(f'{name}: scaled light ground is {(r, g, b)}, expected near white')
PY

if [ -n "${RENDER_OUT:-}" ]; then
    for suite in conduit quick wifi bluetooth wifi-setup youtube panel panel-320; do
        mkdir -p "$RENDER_OUT/$suite"
        cp "$tmp/$suite"/*.ppm "$RENDER_OUT/$suite"/ 2>/dev/null || true
    done
fi
echo "test-iridium-240p: PASS ($frames frames, 320x240 through shared scaler)"
