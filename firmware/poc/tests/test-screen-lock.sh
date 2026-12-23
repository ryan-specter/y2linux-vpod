#!/bin/sh
# test-screen-lock: unit tests for iridium-lock.h against real captured
# osos 2.0.5 files (locked-1234.bin, unlocked-0000.bin), legacy 4-byte files,
# unset defaults, card-absent mirror enforcement, swapped-card protection, and
# all three podium-conduit.c enforcement points (menus, reset, card erase).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
root=$(cd "$poc/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/test_lock.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <assert.h>

static void qkeys(const int *keys, int n)
{
    key_q_head = 0;
    key_q_count = 0;
    for (int i = 0; i < n; i++)
        key_queue[key_q_count++] = keys[i];
}

static void read_exact(const char *path, uint8_t *out, size_t n)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    assert(fread(out, 1, n, f) == n);
    fclose(f);
}

static void write_file_bytes(const char *path, const void *buf, size_t n)
{
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    assert(fwrite(buf, 1, n, f) == n);
    fclose(f);
}

static void mk_dev_dir(const char *drive)
{
    char p[512];
    snprintf(p, sizeof p, "%s/iPod_Control", drive);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/iPod_Control/Device", drive);
    mkdir(p, 0755);
}

static int file_exists(const char *path)
{
    return access(path, F_OK) == 0;
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    const char *locked_bin = argv[1];
    const char *unlocked_bin = argv[2];
    const char *work = argv[3];

    uint32_t guid_hi = 0x000A2700u;
    assert(ir_lock_mask(guid_hi) == 0x5BD0E06Eu);

    /* 1. Captured real osos 2.0.5 files */
    uint8_t cap_locked[32], cap_unlocked[32], enc[32];
    char code[5];
    read_exact(locked_bin, cap_locked, 32);
    read_exact(unlocked_bin, cap_unlocked, 32);
    assert(ir_lock_decode(cap_locked, 32, guid_hi, code) == 1 && strcmp(code, "1234") == 0);
    assert(ir_lock_decode(cap_unlocked, 32, guid_hi, code) == 1 && strcmp(code, "0000") == 0);
    assert(ir_lock_encode_32("1234", guid_hi, enc) == 1);
    assert(memcmp(enc, cap_locked, 32) == 0);
    assert(ir_lock_encode_32("0000", guid_hi, enc) == 1);
    assert(memcmp(enc, cap_unlocked, 32) == 0);

    /* 2. Legacy 4-byte plaintext & corrupt pad rejection */
    assert(ir_lock_decode((const uint8_t *)"9876", 4, guid_hi, code) == 1 && strcmp(code, "9876") == 0);
    assert(ir_lock_decode((const uint8_t *)"98a6", 4, guid_hi, code) == 0);
    uint8_t bad[32];
    memcpy(bad, cap_locked, 32);
    bad[10] ^= 1;
    assert(ir_lock_decode(bad, 32, guid_hi, code) == 0);
    assert(ir_lock_decode(cap_locked, 16, guid_hi, code) == 0);

    /* Set up panel & conduit state for host enforcement checks */
    struct panel p;
    struct inputs in;
    memset(&p, 0, sizeof p);
    memset(&in, 0, sizeof in);
    p.fd = -1;
    p.width = 480; p.height = 360; p.bpp = 32; p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    assert(p.mem && ui_open(&p) == 0);

    char drive[256], drive_empty[256], drive_swap[256], mirror[256];
    char p_locked[320], p_unlocked[320];
    snprintf(drive, sizeof drive, "%s/drive", work);
    snprintf(drive_empty, sizeof drive_empty, "%s/drive-empty", work);
    snprintf(drive_swap, sizeof drive_swap, "%s/drive-swap", work);
    snprintf(mirror, sizeof mirror, "%s/screen-lock", work);
    mkdir(drive, 0755);
    mkdir(drive_empty, 0755);
    mkdir(drive_swap, 0755);
    mk_dev_dir(drive);
    mk_dev_dir(drive_swap);
    snprintf(p_locked, sizeof p_locked, "%s/iPod_Control/Device/_locked", drive);
    snprintf(p_unlocked, sizeof p_unlocked, "%s/iPod_Control/Device/_unlocked", drive);

    setenv("PODIUM_GUID", "000A2700137F2820", 1);
    setenv("IRIDIUM_LOCK_MIRROR", mirror, 1);
    setenv("IRIDIUM_LOCK_DRIVE_DIR", drive, 1);
    setenv("IRIDIUM_LOCK_CID", "cid-card-a", 1);
    xp_systems[0] = 0; /* allows reprise/classic/ipod */

    /* 3. Unset default: never asks on any path */
    struct ir_lock_state st;
    assert(ir_lock_sync_and_load(&st, "cid-card-a") == 0 && st.has_code == 0);
    key_q_head = 0; key_q_count = 0;
    assert(screen_lock_require(&p, &in, 1, "Screen Lock") == 1 && key_q_count == 0);
    assert(screen_lock_require(&p, &in, 0, "Reset") == 1 && key_q_count == 0);

    /* 4. Non-OSOS package (Rockbox-only): never asks even when _locked exists */
    write_file_bytes(p_locked, cap_locked, 32);
    snprintf(xp_systems, sizeof xp_systems, "rockbox:ipod6g");
    assert(package_has_osos() == 0);
    assert(screen_lock_require(&p, &in, 1, "Screen Lock") == 1 && key_q_count == 0);
    assert(screen_lock_require(&p, &in, 0, "Reset") == 1 && key_q_count == 0);
    xp_systems[0] = 0;
    assert(package_has_osos() == 1);

    /* 5. Place 1 (Menus): wrong code "0000" rejected, then "1234" unlocks & flips _locked -> _unlocked */
    const int k_wrong_then_1234[] = {
        KEY_ENTER, KEY_ENTER, KEY_ENTER, KEY_ENTER, /* submit "0000" -> wrong */
        KEY_DOWN, KEY_ENTER,                        /* 1 */
        KEY_DOWN, KEY_DOWN, KEY_ENTER,              /* 2 */
        KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_ENTER,    /* 3 */
        KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_ENTER /* 4 -> unlock */
    };
    qkeys(k_wrong_then_1234, (int)(sizeof k_wrong_then_1234 / sizeof k_wrong_then_1234[0]));
    assert(screen_lock_require(&p, &in, 1, "Screen Lock") == 1);
    assert(key_q_count == 0);
    assert(!file_exists(p_locked) && file_exists(p_unlocked));

    /* Unlocked startup menu no longer asks */
    assert(screen_lock_require(&p, &in, 1, "Screen Lock") == 1 && key_q_count == 0);

    /* 6. Mirror enforcement when card is absent or swapped */
    unlink(p_unlocked);
    write_file_bytes(p_locked, cap_locked, 32);
    assert(ir_lock_sync_and_load(&st, "cid-card-a") == 1 && st.has_code && st.locked);
    setenv("IRIDIUM_LOCK_DRIVE_DIR", drive_empty, 1); /* no iPod_Control/Device */
    assert(ir_lock_sync_and_load(&st, "") == 1 && st.has_code && st.locked && !strcmp(st.code, "1234"));
    /* Different card with no lock file must NOT clear mirror while locked */
    setenv("IRIDIUM_LOCK_DRIVE_DIR", drive_swap, 1);
    assert(ir_lock_sync_and_load(&st, "cid-card-b") == 1 && st.has_code && st.locked && !strcmp(st.code, "1234"));
    setenv("IRIDIUM_LOCK_DRIVE_DIR", drive, 1);
    setenv("IRIDIUM_LOCK_CID", "cid-card-a", 1);

    /* Restore unlocked state for Reset & Erase checks */
    unlink(p_locked);
    write_file_bytes(p_unlocked, cap_unlocked, 32);
    /* Write "1234" to _unlocked (clean state) */
    write_file_bytes(p_unlocked, cap_locked, 32);
    assert(ir_lock_sync_and_load(&st, "cid-card-a") == 1 && st.has_code && !st.locked && !strcmp(st.code, "1234"));

    /* 7. Place 2 (Reset): cancel immediately, then unlock to enter Reset menu (and BACK out) */
    const int k_cancel[] = { KEY_BACK };
    qkeys(k_cancel, 1);
    assert(reset_page(&p, &in) == -1 && key_q_count == 0);
    const int k_1234_back[] = {
        KEY_DOWN, KEY_ENTER,
        KEY_DOWN, KEY_DOWN, KEY_ENTER,
        KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_ENTER,
        KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_ENTER,
        KEY_BACK
    };
    qkeys(k_1234_back, (int)(sizeof k_1234_back / sizeof k_1234_back[0]));
    assert(reset_page(&p, &in) == -1 && key_q_count == 0); /* consumed unlock + Reset BACK */

    /* 8. Place 3 (Card/Drive Erase): format_page & card_reset_page cancel before confirm, or accept 1234 then BACK on confirm */
    qkeys(k_cancel, 1);
    format_page(&p, &in, 0);
    assert(key_q_count == 0);
    qkeys(k_1234_back, (int)(sizeof k_1234_back / sizeof k_1234_back[0]));
    format_page(&p, &in, 1);
    assert(key_q_count == 0); /* unlocked then backed out of confirm_page */

    qkeys(k_cancel, 1);
    card_reset_page(&p, &in);
    assert(key_q_count == 0);

    printf("test-screen-lock: ok\n");
    return 0;
}
EOF

cc -std=gnu99 -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -o "$tmp/test_lock" "$tmp/test_lock.c" -lm -lpthread
"$tmp/test_lock" \
    "$root/docs/evidence/2026-12-23-screen-lock-re/locked-1234.bin" \
    "$root/docs/evidence/2026-12-23-screen-lock-re/unlocked-0000.bin" \
    "$tmp"
