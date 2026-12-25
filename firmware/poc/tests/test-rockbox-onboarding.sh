#!/bin/sh
# test-rockbox-onboarding: host checks for the conduit's Rockbox rules.
#
# Checks:
#   - systems_scan lists PodBox and RockPod beside Rockbox 6G (once each, by
#     their label file), and skips folders without rockbox.bin;
#   - package_rockbox_only is 1 for a Rockbox-only package (e.g. PodBox) and 0
#     for a package that also offers RepriseOS;
#   - package_wants_fat32 follows the single system / remembered target;
#   - rockbox_fork knows ipod6g, podbox and rockpod without a URL file, and
#     another fork only when its .../url file exists;
#   - drive_is_mac spots an HFS+ (type 0xAF) MBR and accepts a FAT32 one;
#   - the Rockbox slot: one row on Home however many builds are installed, a
#     Settings row to change it, and one question in set-up; the choice is what
#     starts, also in the "rockbox" flavour, and Back changes nothing.
#
# Runs on Linux as root in a throwaway container (it writes /data/podium,
# /run/podium-drive and a temporary image in /tmp).
#
# Usage: docker run --rm -v "$PWD":/w -w /w vpod-arm:latest \
#            sh firmware/poc/tests/test-rockbox-onboarding.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
cleanup() {
    rm -rf "$tmp" /data/podium/rb /data/podium/guest
    rm -f /data/podium/experience /data/podium/mode /data/podium/rb-build /run/podium-drive
    rm -f /tmp/rockbox-onboarding-mac.img
}
trap cleanup EXIT INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }

[ "$(id -u)" = 0 ] || fail "run as root in a container: the test writes /data/podium and /run/podium-drive"
[ ! -e /data/podium/experience ] || fail "a player contract already exists; this is not a throwaway system"

cat > "$tmp/t.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <assert.h>
#include <pthread.h>

static void writef(const char *path, const char *s)
{
    FILE *f = fopen(path, "we");
    assert(f);
    fputs(s, f);
    fclose(f);
}

static int row_mode(const char *mode)
{
    for (int i = 0; i < N_SYSTEMS; i++)
        if (!strcmp(SYSTEMS[i].mode, mode))
            return i;
    return -1;
}

static void reset(void)
{
    N_SYSTEMS = 0;
    xp_single[0] = xp_label[0] = xp_systems[0] = 0;
    xp_desktop = xp_reborn = xp_remote = xp_packages = xp_youtube = xp_wireless = 1;
    unlink(MODE_FILE);
}

/* The Rockbox rows of a menu screen: how many there are, and the last one's
 * label and value in *row. */
static int rockbox_rows(int screen, struct row *row)
{
    static struct menu m;
    int n = 0;
    menu_build(&m, screen);
    for (int i = 0; i < m.n; i++)
        if (m.rows[i].kind == ROW_SYSTEM ? rockbox_id(m.rows[i].arg) != NULL
            : m.rows[i].kind == ROW_TOOL && m.rows[i].arg == TOOL_ROCKBOX_SLOT) {
            *row = m.rows[i];
            n++;
        }
    return n;
}

static int keys[2];                 /* the pipe the "keypad" writes to */
static const int *script;           /* keys to press, ended by 0 */

/* Press the scripted keys, one every 0.15 s, as somebody at the player would:
 * a page throws away what was pressed before it came up. */
static void *press(void *unused)
{
    for (const int *k = script; *k; k++) {
        struct input_event e[2];
        memset(e, 0, sizeof e);
        e[0].type = e[1].type = EV_KEY;
        e[0].code = e[1].code = (unsigned short)*k;
        e[0].value = 1;
        usleep(150000);
        assert(write(keys[1], e, sizeof e) == (ssize_t)sizeof e);
    }
    return unused;
}

/* Run the end of set-up with these key presses; leaves the pipe empty. */
static void finish(struct panel *p, struct inputs *in, const int *presses)
{
    pthread_t t;
    script = presses;
    assert(pthread_create(&t, NULL, press, NULL) == 0);
    onboarding_finish(p, in, "Test", "windows");
    pthread_join(t, NULL);
    inputs_drain(in);
    key_press_reset();
}

/* The saved choice, or "" when there is none. */
static const char *slot_file(void)
{
    static char id[40];
    FILE *f = fopen(ROCKBOX_SLOT_FILE, "re");
    id[0] = 0;
    if (f) {
        if (!fgets(id, sizeof id, f))
            id[0] = 0;
        fclose(f);
    }
    id[strcspn(id, "\n")] = 0;
    return id;
}

static void scan(const char *contract);

/* One Rockbox row, whatever is installed, and the owner's choice starts. */
static void slot_checks(void)
{
    static struct panel p;
    struct inputs in;
    struct row r;
    const char *full = "systems=reprise,rockbox,classic\n";

    /* Nothing chosen yet: one row that asks; Rockbox 6G is offered first. */
    unlink(ROCKBOX_SLOT_FILE);
    scan(full);
    assert(rockbox_choices() == 5 && rockbox_slot_chosen() < 0);
    assert(rockbox_rows(SCREEN_HOME, &r) == 1);
    assert(!strcmp(r.label, "Rockbox") && !strcmp(r.value, "Choose a Build"));
    assert(rockbox_slot() == row_mode("rockbox:ipod6g"));
    assert(rockbox_rows(SCREEN_SETTINGS, &r) == 1 && !strcmp(r.label, "Rockbox Build"));

    /* A player that ran RockPod before the slot existed keeps RockPod. */
    writef(MODE_FILE, "rockbox:rockpod");
    assert(rockbox_slot() == row_mode("rockbox:rockpod"));

    /* A saved choice names the row, and wins over what ran last. */
    writef(ROCKBOX_SLOT_FILE, "podbox\n");
    assert(rockbox_rows(SCREEN_HOME, &r) == 1 && !strcmp(r.label, "PodBox"));
    assert(rockbox_rows(SCREEN_SETTINGS, &r) == 1 && !strcmp(r.value, "PodBox"));
    assert(system_index("rockbox") == row_mode("rockbox:podbox"));
    assert(single_system() < 0);                    /* Full opens on its menu */

    /* A build that is gone, or a bad name, is no choice. */
    writef(ROCKBOX_SLOT_FILE, "../../etc\n");
    assert(rockbox_slot_chosen() < 0);

    /* The "rockbox" flavour starts the chosen build by itself. */
    writef(ROCKBOX_SLOT_FILE, "podbox\n");
    scan("single=rockbox\nsystems=rockbox\n");
    assert(single_system() == row_mode("rockbox:podbox") && single_system() >= 0);
    assert(only_system() == single_system());
    assert(!strcmp(onboarding_target_firmware(), "rockbox:podbox"));
    assert(rockbox_rows(SCREEN_HOME, &r) == 1 && !strcmp(r.label, "Start PodBox"));

    /* One named build leaves nothing to choose, whatever the slot says. */
    scan("single=rockbox:rockpod\nsystems=rockbox:rockpod\nlabel=RockPod\n");
    assert(rockbox_choices() == 1 && single_system() == row_mode("rockbox:rockpod"));
    assert(rockbox_rows(SCREEN_HOME, &r) == 1 && !strcmp(r.label, "Start RockPod"));
    assert(rockbox_rows(SCREEN_SETTINGS, &r) == 0);

    /* The end of set-up, with the pages drawn to memory and scripted keys. */
    p.fd = -1;
    p.width = 480; p.height = 360; p.bpp = 32; p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    assert(p.mem && ui_open(&p) == 0 && pipe2(keys, O_NONBLOCK) == 0);
    memset(&in, 0, sizeof in);
    in.fd[0] = keys[0];
    in.count = 1;
    in.opened_ms = now_ms() - 1000;
    unlink(MODE_FILE);
    unlink(ROCKBOX_SLOT_FILE);
    scan(full);
    static const int next[] = { KEY_BACK, KEY_DOWN, KEY_ENTER, 0 };     /* no Wi-Fi, second build */
    static const int leave[] = { KEY_BACK, KEY_BACK, 0 };               /* no Wi-Fi, no choice */
    static const int no_wifi[] = { KEY_BACK, 0 };
    finish(&p, &in, leave);
    assert(!slot_file()[0] && onboarding_take() == ONBOARDING_MENU);
    finish(&p, &in, next);
    assert(!strcmp(slot_file(), rockbox_id(rockbox_slot())) && strcmp(slot_file(), "ipod6g"));
    assert(onboarding_take() == ONBOARDING_MENU);
    writef(ROCKBOX_SLOT_FILE, "rockpod\n");
    finish(&p, &in, no_wifi);                       /* asked once only: it would wait here */
    assert(!strcmp(slot_file(), "rockpod") && onboarding_take() == ONBOARDING_MENU);
    onboarding_force = 1;                           /* "Set up again" asks again */
    static const int first[] = { KEY_BACK, KEY_UP, KEY_UP, KEY_UP, KEY_UP, KEY_ENTER, 0 };
    finish(&p, &in, first);
    assert(!strcmp(slot_file(), "ipod6g") && !onboarding_force);
    onboarding_take();
    unlink(ROCKBOX_SLOT_FILE);
}

static void scan(const char *contract)
{
    writef(EXPERIENCE_FILE, contract);
    reset();
    xp_desktop = xp_reborn = 0;
    experience_load();
    systems_scan();
}

int main(void)
{
    assert(mode_is_rockbox("rockbox"));
    assert(mode_is_rockbox("rockbox:podbox"));
    assert(mode_is_rockbox("rockbox:rockpod"));
    assert(!mode_is_rockbox("rockboxer"));
    assert(!mode_is_rockbox("reprise"));
    assert(!mode_is_rockbox(NULL));

    assert(system("mkdir -p /data/podium/rb/ipod6g /data/podium/rb/podbox "
                  "/data/podium/rb/rockpod /data/podium/rb/other /data/podium/rb/myfork "
                  "/data/podium/rb/orphan /data/podium/guest/classic") == 0);
    writef("/data/podium/rb/ipod6g/rockbox.bin", "x");
    writef("/data/podium/rb/podbox/rockbox.bin", "x");
    writef("/data/podium/rb/podbox/label", "PodBox\nRockbox fork\n");
    writef("/data/podium/rb/rockpod/rockbox.bin", "x");
    writef("/data/podium/rb/rockpod/label", "RockPod\nRockbox fork\n");
    writef("/data/podium/rb/other/rockbox.bin", "x");
    writef("/data/podium/rb/myfork/rockbox.bin", "x");
    writef("/data/podium/rb/myfork/url", "https://example.invalid/myfork.zip\n");
    writef("/data/podium/guest/classic/reprise.bin", "x");

    /* The selector lists the 6G build and each fork beside it, once each. */
    scan("systems=rockbox\n");
    int i6 = row_mode("rockbox:ipod6g"), ipb = row_mode("rockbox:podbox");
    int irp = row_mode("rockbox:rockpod");
    assert(i6 >= 0 && ipb >= 0 && irp >= 0);
    assert(!strcmp(SYSTEMS[i6].label, "Rockbox 6G"));
    assert(!strcmp(SYSTEMS[ipb].label, "PodBox"));
    assert(!strcmp(SYSTEMS[ipb].detail, "Rockbox fork"));
    assert(!strcmp(SYSTEMS[irp].label, "RockPod"));
    assert(row_mode("rockbox:orphan") < 0);        /* no rockbox.bin */
    assert(row_mode("rockbox:stock") < 0);
    assert(package_rockbox_only());

    /* The published forks need no URL file; another fork does. */
    int io = row_mode("rockbox:other"), im = row_mode("rockbox:myfork");
    assert(io >= 0 && im >= 0);
    assert(!strcmp(rockbox_fork(i6), "ipod6g"));
    assert(!strcmp(rockbox_fork(ipb), "podbox"));
    assert(!strcmp(rockbox_fork(irp), "rockpod"));
    assert(rockbox_fork(io) == NULL);
    assert(!strcmp(rockbox_fork(im), "myfork"));

    /* A full Iridium package also offers RepriseOS: not Rockbox-only. */
    scan("systems=reprise,rockbox\n");
    assert(row_mode("reprise") >= 0);
    assert(row_mode("rockbox:podbox") >= 0);
    assert(!package_rockbox_only());

    slot_checks();

    /* A single PodBox package is Rockbox-only and needs FAT32. */
    scan("single=rockbox:podbox\nsystems=rockbox:podbox\n");
    assert(N_SYSTEMS == 1);
    assert(row_mode("rockbox:podbox") == 0);
    assert(package_rockbox_only());
    assert(package_wants_fat32());

    /* A single RepriseOS package does not. */
    scan("single=reprise\nsystems=reprise\n");
    assert(N_SYSTEMS == 1);
    assert(row_mode("reprise") == 0);
    assert(!package_rockbox_only());
    assert(!package_wants_fat32());

    /* drive_is_mac: an MBR partition type 0xAF is HFS+; type 0x0C is FAT32. */
    uint8_t sec[1024];
    memset(sec, 0, sizeof sec);
    sec[510] = 0x55;
    sec[511] = 0xAA;
    sec[446 + 4] = 0xAF;
    FILE *f = fopen("/tmp/rockbox-onboarding-mac.img", "wb");
    assert(f);
    fwrite(sec, 1, sizeof sec, f);
    fclose(f);
    writef("/run/podium-drive", "/tmp/rockbox-onboarding-mac.img\n");
    assert(drive_is_mac() == 1);
    sec[446 + 4] = 0x0C;
    f = fopen("/tmp/rockbox-onboarding-mac.img", "wb");
    assert(f);
    fwrite(sec, 1, sizeof sec, f);
    fclose(f);
    assert(drive_is_mac() == 0);
    unlink("/run/podium-drive");
    puts("test-rockbox-onboarding: PASS");
    return 0;
}
EOF
mkdir -p /data/podium /run
cc -O1 -w -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" -o "$tmp/t" "$tmp/t.c" -lm -lpthread ||
    fail "the conduit does not build on the host"
"$tmp/t"
