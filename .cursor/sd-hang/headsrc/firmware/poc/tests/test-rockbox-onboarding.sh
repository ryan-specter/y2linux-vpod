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
#   - drive_is_mac spots an HFS+ (type 0xAF) MBR and accepts a FAT32 one.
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
    rm -f /data/podium/experience /data/podium/mode /run/podium-drive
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
