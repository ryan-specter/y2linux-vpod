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
# Keep the frames when asked, also when a check fails: they show why.
finish() {
    for suite in ${RENDER_OUT:+conduit dark full quick wifi bluetooth wifi-setup wifi-ctx bt-ctx wifi-dialog youtube panel panel-320}; do
        mkdir -p "$RENDER_OUT/$suite"
        cp "$tmp/$suite"/*.ppm "$RENDER_OUT/$suite"/ 2>/dev/null || true
    done
    [ -z "${RENDER_OUT:-}" ] || cp "$tmp"/log-* "$RENDER_OUT"/ 2>/dev/null || true
    rm -rf "$tmp"
}
trap finish EXIT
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
 * two-pane layout (320x240, pane x=160..319, full height): alpha 0 pixels
 * (stray white at tile (1,1)/(76,1) and grey at left edge row 78) leave the
 * sky unchanged, opaque pixels cover it, and partial alpha blends in both
 * the Light and Dark themes. */
static int pane_check(int dark)
{
    static uint32_t sky[320 * 240], tile[320 * 240];
    const int x0 = 160, y0 = 0, pw = 160, ph = 240;
    memset(sky, 0, sizeof sky);
    memset(tile, 0, sizeof tile);
    ir_osos_pane(sky, 320, 240, x0, y0, pw, ph, IR_ICON_NONE, dark);
    ir_osos_pane(tile, 320, 240, x0, y0, pw, ph, IR_ICON_RADIO, dark);
    int ix0 = 202, iy0 = 81;            /* where the guest draws its tile */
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
    /* On the dark sky this faint pixel can round to the sky's own colour. */
    return got == want && (dark || got != s);
}

static int check_tile_alpha(void)
{
    return pane_check(0) && pane_check(1);
}

/* The arrow belongs to the selected row only, and only when it opens a
 * screen: vPod Drive on the Home menu has one when selected and none
 * otherwise. */
static int check_selector_chevron(struct panel *p, struct menu *m)
{
    int row = -1;
    for (int i = 0; i < m->n && row < 0; i++)
        if (m->rows[i].kind == ROW_OPEN && i > 0 && i < IR_LIST_ROWS)
            row = i;
    if (row < 0)
        return 0;
    int x = IR_SPLIT_W - 15 + 5, y = ir_row_y(row) + 5 + 6;      /* the arrow's solid middle */
    menu_render(p, m, 0, -1, 0);
    int plain = ui.back[y * ui.w + x] == UI_GROUND;
    menu_render(p, m, row, -1, 0);
    return plain && ui.back[y * ui.w + x] == 0xFFFFFF;
}

/* The list scrolls only at its edge: from the top, the bar reaches the last
 * visible row before the first one moves, and going back up does the same. */
static int check_scrolling(void)
{
    int first = 0;
    ir_list_follow(&first, 8, 14);
    if (first != 0) return 0;
    ir_list_follow(&first, 9, 14);
    if (first != 1) return 0;
    ir_list_follow(&first, 1, 14);
    if (first != 1) return 0;
    ir_list_follow(&first, 0, 14);
    return first == 0;
}

/* A tool's error can be any length. However long, a message leaves the title
 * bar and the bar with the choices as they are without it. */
static int check_message_fits(void)
{
    static const struct ui_hint hint[] = {{UG_OK, "OK"}};
    static uint32_t plain[320 * 240], full[320 * 240];
    struct ir_canvas a = { plain, 320, 240 }, b = { full, 320, 240 };
    char text[1400] = "A heading that is long enough to take two lines of its own here\n\n";
    while (strlen(text) < sizeof text - 40)
        strcat(text, "words that go on and on, ");
    ir_dialog(&a, "iPod", "", hint, 1, 0);
    ir_dialog(&b, "iPod", text, hint, 1, 0);
    return !memcmp(plain, full, 320 * IR_LIST_TOP * 4) &&
           !memcmp(plain + 320 * IR_DIALOG_BAR, full + 320 * IR_DIALOG_BAR, 320 * (240 - IR_DIALOG_BAR) * 4);
}

/* Dialog toolbar: chip and scaled glyphs share one baseline with even inset. */
static int check_dialog_toolbar_insets(void)
{
    int tray_h = IR_SKY_DIALOG_M_H, opt_y = IR_DIALOG_BAR + (tray_h - IR_DIALOG_CHIP_H) / 2;
    int baseline = opt_y + (IR_DIALOG_CHIP_H - UI_TITLE.height) / 2 + UI_TITLE.ascent;
    int gh = UI_TITLE.height > 1 ? UI_TITLE.height - 1 : UI_TITLE.height;
    int glyph_top = baseline - UI_TITLE.ascent + 1, glyph_bot = glyph_top + gh;
    int top = glyph_top - opt_y, bot = opt_y + IR_DIALOG_CHIP_H - glyph_bot;

    return top >= 2 && bot >= 2 && top - bot >= -1 && top - bot <= 1;
}

/* First-use copy: a few short sentences, not a screen full. */
static int check_setup_copy(void)
{
    int words = 0, inword = 0;
    for (const char *p = CARD_SETUP_TEXT; *p; p++) {
        if (*p == '\n' || *p == ' ')
            inword = 0;
        else if (!inword)
            words++, inword = 1;
    }
    return words <= 30;
}

/* Put these keys in line for the page; "end" stands for a turn to the last key. */
static void queue_keys(const int *keys, int n, int end)
{
    for (int i = 0; i < n; i++)
        for (int k = keys[i] == end ? 12 : 1; k > 0; k--)
            key_queue[key_q_count++] = keys[i] == end ? KEY_PAGEDOWN : keys[i];
}

/* Every set ends with the keys space, delete and Done, and the wheel stops there.
 * The space key types a space twice; the on-screen Done key finishes the entry. */
static int check_space_entry(struct panel *p, struct inputs *in)
{
    enum { END = -1 };
    static const int keys[] = { END, KEY_UP, KEY_UP, KEY_ENTER, END, KEY_UP, KEY_UP, KEY_ENTER, END, KEY_ENTER };
    for (int set = 0; set < IR_CHARSET_COUNT; set++) {
        char out[8] = "";
        key_q_head = 0;
        key_q_count = 0;
        for (int i = 0; i < set; i++)       /* Play brings the next set */
            key_queue[key_q_count++] = KEY_PLAYPAUSE;
        queue_keys(keys, sizeof keys / sizeof keys[0], END);
        if (text_entry_ex(p, in, "Your name", NULL, out, sizeof out, 0, "") != 1 ||
            strcmp(out, "  ") != 0)
            return 0;
    }
    return 1;
}

/* Next types a space on a non-live field too, as Better Keyboard and the
 * iPod's own keyboard do; Done on the strip finishes the entry. */
static int check_next_space(struct panel *p, struct inputs *in)
{
    enum { END = -1 };
    static const int keys[] = { KEY_ENTER, KEY_RIGHT, END, KEY_ENTER };
    char out[8] = "";
    key_q_head = 0;
    key_q_count = 0;
    queue_keys(keys, sizeof keys / sizeof keys[0], END);
    return text_entry_ex(p, in, "Your name", NULL, out, sizeof out, 0, "") == 1 &&
           strcmp(out, "A ") == 0;
}

/* Name entry opens on ABC: Play is not needed, Center types a capital, then
 * the strip returns to abc. Previous takes the last letter away. */
static int check_name_caps(struct panel *p, struct inputs *in)
{
    enum { END = -1 };
    static const int keys[] = { KEY_ENTER, KEY_ENTER, KEY_ENTER, KEY_LEFT, END, KEY_ENTER };
    char out[8] = "";
    key_q_head = 0;
    key_q_count = 0;
    queue_keys(keys, sizeof keys / sizeof keys[0], END);
    return text_entry_ex(p, in, "Your name", NULL, out, sizeof out, 0, "") == 1 &&
           strcmp(out, "Aa") == 0;
}

/* The next keys a page reads, so a page that waits for input can be drawn. */
static void press(int a, int b)
{
    key_queue[0] = a;
    key_queue[1] = b;
    key_q_head = 0;
    key_q_count = b ? 2 : 1;
}

/* The card: the iPod's share stops where the player's Linux system would get less than its
 * minimum, and a card that gave it less before is left as it is. */
static int check_card_share(struct panel *p, struct inputs *in)
{
    static const struct { long card, min; int top; } cards[] = {
        {122000, 8192, 95}, {59600, 4096, 95}, {29800, 2048, 95}, {14900, 2048, 90},
        {7600, 2048, 75}, {3700, 1850, 50},
    };
    for (size_t i = 0; i < sizeof cards / sizeof cards[0]; i++) {
        int want = 90;
        press(KEY_DOWN, KEY_ENTER);
        if (system_min_mb(cards[i].card) != cards[i].min || space_top(cards[i].card, cards[i].min) != cards[i].top ||
            space_page(p, in, cards[i].card, cards[i].min, &want, -1, -1) != 1 || want != cards[i].top)
            return 0;
    }
    return 1;
}

/* Each firmware package lists its own update and no other firmware's. */
static int check_update_rows(void)
{
    static struct menu m;
    snprintf(xp_single, sizeof xp_single, "rockbox:podbox");
    snprintf(xp_systems, sizeof xp_systems, "rockbox:podbox");
    snprintf(xp_label, sizeof xp_label, "PodBox");
    system_add("PodBox build", "Player", "rockbox:podbox");
    int i = N_SYSTEMS - 1, named = !strcmp(system_name(i), "PodBox");
    int stock = experience_allows("rockbox") || experience_allows("reprise");
    menu_build(&m, SCREEN_TOOLS);
    for (int k = 0; k < m.n; k++)
        if (strstr(m.rows[k].label, "Rockbox") || strstr(m.rows[k].label, "RepriseOS"))
            stock = 1;
    snprintf(xp_single, sizeof xp_single, "reprise");
    snprintf(xp_systems, sizeof xp_systems, "reprise");
    snprintf(xp_label, sizeof xp_label, "RepriseOS");
    for (int id = SCREEN_HOME; id <= SCREEN_REMOTE; id++) {
        menu_build(&m, id);
        for (int k = 0; k < m.n; k++)
            if (strstr(m.rows[k].label, "Rockbox") || strstr(m.rows[k].label, "PodBox"))
                stock = 1;
    }
    xp_single[0] = xp_systems[0] = xp_label[0] = 0;
    N_SYSTEMS--;
    return named && !stock;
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
        fprintf(stderr, "FAIL: the set-up copy is longer than 30 words\n");
        return 1;
    }
    struct inputs in;
    memset(&in, 0, sizeof in);
    if (!check_space_entry(&p, &in)) {
        fprintf(stderr, "FAIL: the keyboard cannot type a space on every character set\n");
        return 1;
    }
    if (!check_next_space(&p, &in)) {
        fprintf(stderr, "FAIL: Next does not type a space, or Done does not finish text entry\n");
        return 1;
    }
    if (!check_name_caps(&p, &in)) {
        fprintf(stderr, "FAIL: name entry does not start on ABC and return to abc\n");
        return 1;
    }
    system_add("iPod", "Classic", "ipod");
    system_add("Rockbox", "Player", "rockbox");
    system_add("Linux", "Desktop", "linux");
    snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", "Iridium");
    struct menu m;
    menu_build(&m, SCREEN_HOME);
    if (!check_selector_chevron(&p, &m)) {
        fprintf(stderr, "FAIL: the arrow is not on the selected row only\n");
        return 1;
    }
    if (!check_update_rows()) {
        fprintf(stderr, "FAIL: a package shows another firmware's update\n");
        return 1;
    }
    if (!check_scrolling()) {
        fprintf(stderr, "FAIL: the list does not scroll at its edge\n");
        return 1;
    }
    menu_render(&p, &m, 0, -1, 0);
    dump(&p, dir, "conduit-home");
    menu_build(&m, SCREEN_SETTINGS);
    menu_render(&p, &m, 1, -1, 0);
    dump(&p, dir, "conduit-settings");
    menu_build(&m, SCREEN_DRIVE);
    menu_render(&p, &m, 1, -1, 0);
    dump(&p, dir, "conduit-drive");
    static const struct ui_hint hints[] = {{UG_OK, "Set Up"}, {UG_BACK, "Not Now"}};
    message_render_hints(&p, IR_SYM_CARD, "New microSD Card", CARD_SETUP_TEXT, hints, 2);
    dump(&p, dir, "conduit-onboarding");
    int share = 80;
    press(KEY_BACK, 0);
    space_page(&p, &in, 122000, system_min_mb(122000), &share, 9500, 2048);
    dump(&p, dir, "conduit-space");
    press(KEY_BACK, 0);
    confirm_page(&p, &in, IR_SYM_SYNC, "Update RepriseOS",
                 "Install the latest RepriseOS?\n\nYour music and settings stay on your iPod.", "Install");
    dump(&p, dir, "conduit-confirm");
    press(KEY_BACK, 0);
    confirm_page(&p, &in, IR_SYM_CARD, "Set Up microSD Card",
                 "Set up this card?\n\n"
                 "Everything on it is erased. Your Y2 restarts now to prepare the card. "
                 "Don't take the card out.", "Erase and Restart");
    dump(&p, dir, "conduit-erase");
    char typed[64] = "";
    press(KEY_BACK, KEY_BACK);
    text_entry_ex(&p, &in, "Your name", "Turn the wheel to choose letters.", typed, sizeof typed, 0, "Ryan");
    dump(&p, dir, "conduit-entry");
    ui_open(&p);
    onboard_card_page(&p, 0, 0);
    dump(&p, dir, "conduit-insert-microsd");
    onboard_card_page(&p, 1, 0);
    dump(&p, dir, "conduit-please-wait");
    ir_boot_screen_loading(ui.back, 0);
    ui_present(&p);
    dump(&p, dir, "conduit-boot");
    /* The SSH login page in the tool's own format (one item per line), with a
     * made-up password. */
    struct ir_canvas login = ui_canvas();
    ir_sky_login(&login, "Login",
        "User: root\nPassword: SAMPLE7PASS\nWi-Fi: 192.168.1.197\nUSB: 10.42.0.1\n"
        "Off while the iPod runs. Change it in Settings > Remote Access.\n");
    ui_present(&p);
    dump(&p, dir, "conduit-ssh");
    struct ir_canvas einfo = ui_canvas();
    extras_info_render(&einfo, "Spore Origins", "1.0", "vPod games", "44564480", "None",
                       "installed", "Click-wheel game for your iPod. Grow your creature through tidepool stages and unlock new parts using the wheel.");
    ui_present(&p);
    dump(&p, dir, "conduit-extras-info");
    if (!check_message_fits()) {
        fprintf(stderr, "FAIL: a long message runs into the title bar or the buttons\n");
        return 1;
    }
    if (!check_dialog_toolbar_insets()) {
        fprintf(stderr, "FAIL: dialog toolbar chip/glyph vertical inset\n");
        return 1;
    }
    if (!check_card_share(&p, &in)) {
        fprintf(stderr, "FAIL: the card's Linux side gets less than its minimum\n");
        return 1;
    }
    press(KEY_ENTER, 0);
    share = 95;
    space_page(&p, &in, 29800, system_min_mb(29800), &share, -1, -1);
    dump(&p, dir, "conduit-card-share");
    press(KEY_BACK, 0);
    card_setup_wizard(&p, &in, 3700, 1);
    dump(&p, dir, "conduit-card-too-small");
    /* A one-choice alert: Menu/Back must not count as Select, or the question
     * under a finished alert is answered by the dismiss key. */
    message_render(&p, IR_SYM_DONE, "iPod", "You're all set");
    press(KEY_BACK, 0);
    if (page_wait(&in) != KEY_BACK) {
        fprintf(stderr, "FAIL: Menu/Back on a one-choice alert did not return Back\n");
        return 1;
    }
    message_render(&p, IR_SYM_DONE, "iPod", "You're all set");
    press(KEY_ENTER, 0);
    if (page_wait(&in) != KEY_ENTER) {
        fprintf(stderr, "FAIL: Select on a one-choice alert did not return Enter\n");
        return 1;
    }
    /* A download as the tools report it: 1 MB a second, 6.4 of 21.5 MB in. */
    struct ir_canvas c = ui_canvas();
    struct ir_progress g = { .pct = -1 };
    ir_progress_line(&g, "@download 5400000 21500000 RepriseOS 0.5.5", 1000);
    ir_progress_line(&g, "@download 6400000 21500000 RepriseOS 0.5.5", 2000);
    if (g.pct != 29 || strcmp(g.doing, "Downloading RepriseOS 0.5.5") ||
        strcmp(g.detail, "6.4 of 21.5 MB, 1.0 MB/s, 15 seconds left")) {
        fprintf(stderr, "FAIL: download line reads %d%% \"%s\" \"%s\"\n", g.pct, g.doing, g.detail);
        return 1;
    }
    ir_progress_draw(&c, "iPod", &g, 2000);
    ui_present(&p);
    dump(&p, dir, "conduit-progress");
    if (!ir_progress_line(&g, "@progress 80 Installing RepriseOS", 3000) || g.pct != 80 || g.detail[0] ||
        ir_progress_line(&g, "ok: done", 3000)) {
        fprintf(stderr, "FAIL: a step or an answer is read as something else\n");
        return 1;
    }
    busy_render(&p, "iPod", "Erasing", "Keep your Y2 turned on.");
    dump(&p, dir, "conduit-busy");
    ir_sky_capacity(&c, "Ryan's iPod", "5.6 GB Used", "90.8 GB Free", 6);
    ir_sky_dots(&c, 0, ABOUT_PAGES);
    ui_present(&p);
    dump(&p, dir, "conduit-about");
    press(KEY_BACK, 0);
    about_page(&p, &in, ABOUT_VERSIONS);
    dump(&p, dir, "conduit-about-versions");
    press(KEY_BACK, 0);
    about_page(&p, &in, ABOUT_UPDATE);
    dump(&p, dir, "conduit-about-update");
    press(KEY_BACK, 0);
    about_page(&p, &in, ABOUT_CREDITS);
    dump(&p, dir, "conduit-about-credits");
    menu_build(&m, SCREEN_GENERAL);
    menu_render(&p, &m, 0, -1, 0);
    dump(&p, dir, "conduit-general");
    ir_sky_lock(&c, "Screen Lock", "1234", 1, "Enter Combination", NULL);
    ui_present(&p);
    dump(&p, dir, "conduit-lock");
    setenv("IRIDIUM_UPSCALE", "0", 1);
    menu_build(&m, SCREEN_HOME);
    menu_render(&p, &m, 0, -1, 0);
    dump(&p, dir, "conduit-home-upscale-off");
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -o "$tmp/render" "$tmp/render.c" -lm -lpthread || fail "conduit render harness does not build"
# Iridium's keyboard and the one for RepriseOS have the same keys.
keyboard=$poc/../../repriseOS-extensions/extensions/better-keyboard
cc -std=gnu99 -Wall -Wextra -Werror -I"$poc" -I"$keyboard" -I"$keyboard/../shared" -o "$tmp/charset" \
    "$poc/tests/test-charset-shift.c" "$keyboard/sets.c" || fail "the check of the characters does not build"
"$tmp/charset" || fail "Iridium's keyboard and Better Keyboard differ"
mkdir -p "$tmp/conduit"
IRIDIUM_STATE_DIR="$tmp/state" IRIDIUM_THEME=light "$tmp/render" "$tmp/conduit"
# Dark, and the battery marks: charging keeps the level and adds the bolt,
# full shows the plug.
mkdir -p "$tmp/dark" "$tmp/full"
printf '{"battery":{"percent":40,"status":"Charging","charging":true,"full_latched":false}}' > "$tmp/charging.json"
printf '{"battery":{"percent":100,"status":"Full","charging":false,"full_latched":true}}' > "$tmp/full.json"
IRIDIUM_POWER_JSON="$tmp/charging.json" IRIDIUM_STATE_DIR="$tmp/state" IRIDIUM_THEME=dark "$tmp/render" "$tmp/dark"
IRIDIUM_POWER_JSON="$tmp/full.json" IRIDIUM_STATE_DIR="$tmp/state" IRIDIUM_THEME=light "$tmp/render" "$tmp/full"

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
    ir_boot_screen_loading(src, 0);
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
printf '%s\n' "$*" >> "${PODIUM_RADIO_LOG:-/dev/null}"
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
radio_run() {    # radio_run SUITE ARGS... (keys in radio_keys)
    suite=$1; shift
    rm -rf "$tmp/$suite"; mkdir -p "$tmp/$suite"
    PODIUM_RADIO_TEST="$tmp/$suite" PODIUM_RADIO_CTL="$tmp/ctl" \
    PODIUM_RADIO_LOG="${radio_log:-/dev/null}" \
    PODIUM_RADIO_KEYS="${radio_keys:-b}" IRIDIUM_STATE_DIR="$tmp/state" \
    IRIDIUM_UPSCALE=1 IRIDIUM_ENHANCE=1 IRIDIUM_THEME=light \
        "$tmp/podium-radio" "$@" >/dev/null 2>&1 || true
}
radio_keys=b; radio_log=/dev/null
radio_run quick
radio_run wifi wifi
radio_run bluetooth bluetooth
radio_run wifi-setup wifi-setup
# Long press Select opens the RepriseOS context menu: Scan first, Toggle second,
# Cancel third. Navigating to the dialog's Cancel returns to the list.
radio_keys=csb; radio_log="$tmp/log-wifi-ctx"; radio_run wifi-ctx wifi wifi
radio_keys=cdsb; radio_log="$tmp/log-bt-ctx"; radio_run bt-ctx bluetooth bluetooth
radio_keys=ddsbb; radio_log="$tmp/log-wifi-dialog"; radio_run wifi-dialog wifi wifi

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
IRIDIUM_YT_TEST="$tmp/youtube" IRIDIUM_YT_KEYS="dsppb" \
IRIDIUM_YT_CTL="$tmp/ytctl" IRIDIUM_STATE_DIR="$tmp/state" \
IRIDIUM_UPSCALE=1 IRIDIUM_ENHANCE=1 IRIDIUM_THEME=light \
    "$tmp/iridium-youtube" >/dev/null 2>&1 || fail "iridium-youtube render failed"

# --- checks -----------------------------------------------------------------
frames=0
for f in "$tmp"/conduit/*.ppm "$tmp"/quick/*.ppm "$tmp"/wifi/*.ppm \
         "$tmp"/bluetooth/*.ppm "$tmp"/wifi-setup/*.ppm "$tmp"/wifi-ctx/*.ppm \
         "$tmp"/bt-ctx/*.ppm "$tmp"/wifi-dialog/*.ppm "$tmp"/youtube/*.ppm \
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
python3 - "$tmp" <<'PY' || fail "the battery does not show its level with the bolt, or the plug when full"
import sys
def batt(name):
    raw = open(f'{sys.argv[1]}/{name}/conduit-general.ppm', 'rb').read().split(b'\n', 1)[1]
    return [raw[(y * 480 + x) * 3:(y * 480 + x) * 3 + 3] for y in range(0, 30) for x in range(430, 475)]
def green(px):
    return sum(1 for r, g, b in px if g > r + 40 and g > b + 40)
plain, charging, full = batt('conduit'), batt('dark'), batt('full')
if not 0 < green(charging) < green(plain):
    sys.exit(f'charging at 40 % shows {green(charging)} green pixels, unplugged {green(plain)}')
if full == plain:
    sys.exit('full looks like running on battery')
PY
[ -s "$tmp/conduit/conduit-home.ppm" ] || fail "no selector frame"
[ -s "$tmp/panel/light.ppm" ] || fail "no iridium-panel Light 480 frame"
[ -s "$tmp/panel/dark.ppm" ] || fail "no iridium-panel Dark 480 frame"
for f in light dark msg-light msg-dark wide; do
    [ -s "$tmp/panel-320/$f.ppm" ] || fail "no iridium-panel 320x240 frame $f"
done
[ -s "$tmp/quick/000.ppm" ] || fail "no Quick Menu frame"
[ -s "$tmp/wifi/001.ppm" ] || fail "no Wi-Fi frame"
[ -s "$tmp/bluetooth/001.ppm" ] || fail "no Bluetooth list frame"
[ -s "$tmp/wifi-ctx/002.ppm" ] || fail "no Wi-Fi context menu frame"
[ -s "$tmp/bt-ctx/002.ppm" ] || fail "no Bluetooth context menu frame"
[ -s "$tmp/wifi-dialog/004.ppm" ] || fail "no saved network dialog frame"
[ "$(grep -c '^wifi-scan' "$tmp/log-wifi-ctx")" -ge 2 ] || fail "the Wi-Fi context Scan row did not start a new scan"
grep -Eq '^bt-power[[:space:]]+off' "$tmp/log-bt-ctx" || fail "the Bluetooth context Toggle row did not switch off"
[ "$(grep -Ec '^bt-scan[[:space:]]+8' "$tmp/log-bt-ctx")" = 1 ] || fail "Bluetooth context Toggle also scanned"
grep -Eq '^wifi-(join|forget)' "$tmp/log-wifi-dialog" && fail "cancelling the saved network dialog acted on it"
[ "$(ls "$tmp/wifi-dialog" | wc -l)" -ge 2 ] || fail "cancelling the saved network dialog left the page"
[ -s "$tmp/youtube/000.ppm" ] || fail "no YouTube Music home frame"
# Frames: 000-001 YouTube Music list (selection move), then the search's keyboard:
# 002 capitals, 003 digits and signs, 004 capitals again, 005 the list after Menu.
for i in 002 003 004 005; do
    [ -s "$tmp/youtube/$i.ppm" ] || fail "no keyboard frame $i"
done
cmp -s "$tmp/youtube/002.ppm" "$tmp/youtube/003.ppm" && fail "Play does not bring the digits and signs"
cmp -s "$tmp/youtube/003.ppm" "$tmp/youtube/004.ppm" && fail "Play does not bring the letters back"

# 240p native (upscale off) must keep a 320x240 centre and black borders.
python3 - "$tmp/conduit/conduit-home-upscale-off.ppm" <<'PY' || fail "upscale-off frame is not native 320x240 centred"
import sys
w, h = 480, 360
raw = open(sys.argv[1], 'rb').read().split(b'\n', 1)[1]
def px(x, y):
    i = (y * w + x) * 3
    return raw[i], raw[i+1], raw[i+2]
for x, y in ((10, 10), (470, 10), (10, 350), (470, 350), (60, 180), (420, 180)):
    if px(x, y) != (0, 0, 0):
        sys.exit(f'border pixel {x},{y} is not black: {px(x,y)}')
if px(240, 180) == (0, 0, 0):
    sys.exit('centre pixel is black')
PY

# The Wi-Fi and Bluetooth lists are full-width RepriseOS lists: the selection
# bar reaches the right edge and there is no split pane. The network pages open
# with a working scan page, so their list is 001; the context menus are 002.
python3 - "$tmp/wifi/001.ppm" "$tmp/bluetooth/001.ppm" \
         "$tmp/wifi-ctx/002.ppm" "$tmp/bt-ctx/002.ppm" <<'PY' || fail "a network list is not a full-width RepriseOS list"
import sys
for path in sys.argv[1:]:
    raw = open(path, 'rb').read().split(b'\n', 1)[1]
    def px(x, y):
        i = (y * 480 + x) * 3
        return raw[i], raw[i + 1], raw[i + 2]
    r, g, b = px(450, 48)
    if not (b > 180 and b > r + 100):
        sys.exit(f'{path}: selected row does not reach the right edge: {(r, g, b)}')
    if min(px(450, 300)) < 235:
        sys.exit(f'{path}: the right side has a pane instead of list ground: {px(450, 300)}')
PY

# Art tiles (Quick Menu, YouTube Music): the tile's alpha 0 pixels hold stray
# white (top corners) and grey (left edge, row 78) in the OSOS asset; composited
# through the mask they leave the sky untouched.
python3 - "$tmp/quick/000.ppm" "$tmp/youtube/000.ppm" <<'PY' || fail "art tile alpha edge is visible"
import sys
for path in sys.argv[1:]:
    raw = open(path, 'rb').read().split(b'\n', 1)[1]
    def px(x, y):
        i = (y * 480 + x) * 3
        return raw[i], raw[i + 1], raw[i + 2]
    # Corners of the 78x121 tile at (202, 81), scaled 1.5x: no near-white
    # speck of the asset's hidden pixels.
    for x0, y0 in ((302, 120), (415, 120)):
        for y in range(y0, y0 + 5):
            for x in range(x0, x0 + 6):
                if max(px(x, y)) > 210:
                    sys.exit(f'{path}: bright tile corner at {x},{y}: {px(x,y)}')
PY

# Text on the pane is white and the list's selected row is the firmware's blue.
python3 - "$tmp/quick/000.ppm" "$tmp/conduit/conduit-home.ppm" <<'PY' || fail "a split menu is not drawn as on the iPod"
import sys
for path in sys.argv[1:]:
    raw = open(path, 'rb').read().split(b'\n', 1)[1]
    def px(x, y):
        i = (y * 480 + x) * 3
        return raw[i], raw[i + 1], raw[i + 2]
    r, g, b = px(4, 48)
    if not (b > 180 and b > r + 100):
        sys.exit(f'{path}: selected row is {(r, g, b)}')
    if not any(min(px(x, y)) > 235 for y in range(34, 56) for x in range(250, 470)):
        sys.exit(f'{path}: no heading on the pane')
    if min(px(236, 300)) < 235:
        sys.exit(f'{path}: the list does not reach the half-way line')
    if max(px(243, 300)) > 200:
        sys.exit(f'{path}: the pane does not start at the half-way line')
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

echo "test-iridium-240p: PASS ($frames frames, 320x240 through shared scaler)"
