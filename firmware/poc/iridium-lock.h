/*
 * iridium-lock.h - iPod Classic 2.0.5 / RepriseOS Screen Lock compatibility.
 *
 * Verified on osos.bin and live emulator dumps
 * (docs/evidence/2026-12-23-screen-lock-re/README.md):
 *   - Storage: <drive>/iPod_Control/Device/_locked (locked) or _unlocked (unlocked).
 *     Neither file present means no combination is set.
 *   - Format: 32 bytes (8 little-endian uint32_t words). Plaintext is 4 ASCII
 *     digits at [0..3] followed by literal 0x04..0x1F at [4..31].
 *   - XOR mask: 0xA4253891u ^ (~guid_hi32), where guid_hi32 is the upper 32 bits
 *     of the 64-bit FireWire GUID (SysInfo + 0x3C).
 *   - Legacy 4-byte format: 4 plaintext ASCII digits without XOR.
 *
 * Mirrors the XOR'd 32-byte record to /data/iridium/screen-lock (mode 0600) so
 * lock enforcement survives removing the microSD card.
 */
#ifndef IRIDIUM_LOCK_H
#define IRIDIUM_LOCK_H

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define IR_LOCK_XOR_CONST       0xA4253891u
#define IR_LOCK_DEFAULT_GUID_HI 0x000A2700u
#define IR_LOCK_MIRROR_DEFAULT  "/data/iridium/screen-lock"
#define IR_LOCK_RECORD_LEN      32

#define IR_LOCK_FN static __attribute__((unused))

struct ir_lock_state {
    int has_code;          /* 1 if a combination is set, 0 if none */
    int locked;            /* 1 if currently locked (_locked), 0 if _unlocked */
    char code[5];          /* 4 ASCII digits + NUL when has_code != 0 */
    uint8_t raw[32];       /* 32-byte XOR'd record for mirroring */
    char cid[64];          /* optional microSD CID that supplied this state */
};

IR_LOCK_FN uint32_t ir_lock_mask(uint32_t guid_hi)
{
    return IR_LOCK_XOR_CONST ^ (~guid_hi);
}

IR_LOCK_FN int ir_lock_parse_guid_hi(const char *s, uint32_t *out_hi)
{
    if (!s)
        return 0;
    while (*s && isspace((unsigned char)*s))
        s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    char hex[17];
    int n = 0;
    for (; s[n] && n < 16; n++) {
        if (!isxdigit((unsigned char)s[n]))
            break;
        hex[n] = s[n];
    }
    if (n != 16)
        return 0;
    hex[16] = 0;
    unsigned long long val = strtoull(hex, NULL, 16);
    *out_hi = (uint32_t)(val >> 32);
    return 1;
}

IR_LOCK_FN int ir_lock_guid_from_file(const char *path, uint32_t *out_hi)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    char line[256];
    int found = 0;
    while (!found && fgets(line, sizeof line, f)) {
        const char *p = NULL;
        if ((p = strstr(line, "guid=")) != NULL)
            found = ir_lock_parse_guid_hi(p + 5, out_hi);
        else if ((p = strstr(line, "FireWireGUID")) != NULL) {
            p += 12;
            while (*p == ':' || *p == '=' || *p == ' ' || *p == '\t')
                p++;
            found = ir_lock_parse_guid_hi(p, out_hi);
        } else {
            found = ir_lock_parse_guid_hi(line, out_hi);
        }
    }
    fclose(f);
    return found;
}

IR_LOCK_FN uint32_t ir_lock_guid_hi32(void)
{
    uint32_t hi = IR_LOCK_DEFAULT_GUID_HI;
    const char *env = getenv("PODIUM_GUID");
    if (env && ir_lock_parse_guid_hi(env, &hi))
        return hi;
    if (ir_lock_guid_from_file("/data/podium/real-identity", &hi))
        return hi;
    if (ir_lock_guid_from_file("/data/podium/firewire-guid", &hi))
        return hi;
    return IR_LOCK_DEFAULT_GUID_HI;
}

IR_LOCK_FN uint32_t ir_lock_get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

IR_LOCK_FN void ir_lock_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

IR_LOCK_FN int ir_lock_digits_ok(const uint8_t *p)
{
    for (int i = 0; i < 4; i++)
        if (p[i] < '0' || p[i] > '9')
            return 0;
    return 1;
}

IR_LOCK_FN int ir_lock_encode_32(const char code[4], uint32_t guid_hi, uint8_t out[32])
{
    if (!code || !ir_lock_digits_ok((const uint8_t *)code))
        return 0;
    uint8_t plain[32];
    for (int i = 0; i < 32; i++)
        plain[i] = (uint8_t)i;
    memcpy(plain, code, 4);
    uint32_t mask = ir_lock_mask(guid_hi);
    for (int i = 0; i < 8; i++)
        ir_lock_put_le32(out + i * 4, ir_lock_get_le32(plain + i * 4) ^ mask);
    return 1;
}

IR_LOCK_FN int ir_lock_decode(const uint8_t *buf, size_t len, uint32_t guid_hi, char out_code[5])
{
    if (!buf || !out_code)
        return 0;
    if (len == 4) {
        if (!ir_lock_digits_ok(buf))
            return 0;
        memcpy(out_code, buf, 4);
        out_code[4] = 0;
        return 1;
    }
    if (len != 32)
        return 0;
    uint8_t plain[32];
    uint32_t mask = ir_lock_mask(guid_hi);
    for (int i = 0; i < 8; i++)
        ir_lock_put_le32(plain + i * 4, ir_lock_get_le32(buf + i * 4) ^ mask);
    if (!ir_lock_digits_ok(plain))
        return 0;
    for (int i = 4; i < 32; i++)
        if (plain[i] != (uint8_t)i)
            return 0;
    memcpy(out_code, plain, 4);
    out_code[4] = 0;
    return 1;
}

IR_LOCK_FN void ir_lock_mirror_path(char *buf, size_t sz)
{
    const char *env = getenv("IRIDIUM_LOCK_MIRROR");
    snprintf(buf, sz, "%s", (env && env[0]) ? env : IR_LOCK_MIRROR_DEFAULT);
}

IR_LOCK_FN int ir_lock_hex_nibble(char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F')
        return ch - 'A' + 10;
    return -1;
}

IR_LOCK_FN int ir_lock_save_mirror(const struct ir_lock_state *st)
{
    char path[256], tmp[272];
    ir_lock_mirror_path(path, sizeof path);
    if (!st || !st->has_code) {
        unlink(path);
        return 0;
    }
    char dir[256];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = 0;
        mkdir(dir, 0755);
    }
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "we");
    if (!f)
        return -1;
    fchmod(fileno(f), 0600);
    fprintf(f, "locked=%d\nraw=", st->locked ? 1 : 0);
    for (int i = 0; i < 32; i++)
        fprintf(f, "%02x", st->raw[i]);
    fprintf(f, "\ncid=%s\n", st->cid);
    int ok = (fflush(f) == 0 && fsync(fileno(f)) == 0);
    if (fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

IR_LOCK_FN int ir_lock_load_mirror(struct ir_lock_state *st, uint32_t guid_hi)
{
    char path[256];
    ir_lock_mirror_path(path, sizeof path);
    memset(st, 0, sizeof *st);
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    char line[256];
    int got_raw = 0, locked = 0;
    uint8_t raw[32];
    char cid[64] = "";
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "locked=", 7)) {
            locked = atoi(line + 7) ? 1 : 0;
        } else if (!strncmp(line, "raw=", 4)) {
            const char *hx = line + 4;
            if (strlen(hx) == 64) {
                int ok = 1;
                for (int i = 0; i < 32; i++) {
                    int a = ir_lock_hex_nibble(hx[i * 2]);
                    int b = ir_lock_hex_nibble(hx[i * 2 + 1]);
                    if (a < 0 || b < 0) {
                        ok = 0;
                        break;
                    }
                    raw[i] = (uint8_t)((a << 4) | b);
                }
                got_raw = ok;
            }
        } else if (!strncmp(line, "cid=", 4)) {
            snprintf(cid, sizeof cid, "%s", line + 4);
        }
    }
    fclose(f);
    if (!got_raw || !ir_lock_decode(raw, 32, guid_hi, st->code)) {
        memset(st, 0, sizeof *st);
        return 0;
    }
    st->has_code = 1;
    st->locked = locked;
    memcpy(st->raw, raw, 32);
    snprintf(st->cid, sizeof st->cid, "%s", cid);
    return 1;
}

IR_LOCK_FN int ir_lock_read_file(const char *path, uint8_t buf[64], size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, 64, f);
    fclose(f);
    *out_len = n;
    return 1;
}

/* Returns:
 *   1  valid _locked or _unlocked loaded into *st
 *   0  <drive_root>/iPod_Control/Device exists, neither file exists (unset)
 *  -1  drive_root does not contain iPod_Control/Device (card absent/unmounted) */
IR_LOCK_FN int ir_lock_load_from_dir(const char *drive_root, uint32_t guid_hi,
                                     struct ir_lock_state *st)
{
    char dev_dir[512], p_locked[560], p_unlocked[560];
    struct stat sb;
    memset(st, 0, sizeof *st);
    if (!drive_root || !drive_root[0])
        return -1;
    snprintf(dev_dir, sizeof dev_dir, "%s/iPod_Control/Device", drive_root);
    if (stat(dev_dir, &sb) != 0 || !S_ISDIR(sb.st_mode))
        return -1;
    snprintf(p_locked, sizeof p_locked, "%s/_locked", dev_dir);
    snprintf(p_unlocked, sizeof p_unlocked, "%s/_unlocked", dev_dir);
    uint8_t buf[64];
    size_t len = 0;
    int is_locked = 0;
    if (ir_lock_read_file(p_locked, buf, &len)) {
        is_locked = 1;
    } else if (ir_lock_read_file(p_unlocked, buf, &len)) {
        is_locked = 0;
    } else {
        return 0;
    }
    if (!ir_lock_decode(buf, len, guid_hi, st->code))
        return 0;
    st->has_code = 1;
    st->locked = is_locked;
    if (len == 32)
        memcpy(st->raw, buf, 32);
    else
        ir_lock_encode_32(st->code, guid_hi, st->raw);
    return 1;
}

IR_LOCK_FN int ir_lock_write_dir(const char *drive_root, const struct ir_lock_state *st,
                                 uint32_t guid_hi)
{
    if (!drive_root || !drive_root[0] || !st || !st->has_code)
        return -1;
    uint8_t raw[32];
    if (!ir_lock_encode_32(st->code, guid_hi, raw))
        return -1;
    char dev_dir[512], target[560], other[560], tmp[576];
    snprintf(dev_dir, sizeof dev_dir, "%s/iPod_Control/Device", drive_root);
    snprintf(target, sizeof target, "%s/%s", dev_dir, st->locked ? "_locked" : "_unlocked");
    snprintf(other, sizeof other, "%s/%s", dev_dir, st->locked ? "_unlocked" : "_locked");
    snprintf(tmp, sizeof tmp, "%s.new", target);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -1;
    int ok = (fwrite(raw, 1, 32, f) == 32 && fflush(f) == 0 && fsync(fileno(f)) == 0);
    if (fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, target) != 0) {
        unlink(tmp);
        return -1;
    }
    unlink(other);
    return 0;
}

IR_LOCK_FN int ir_lock_sync_and_load(struct ir_lock_state *st, const char *cid)
{
    uint32_t guid_hi = ir_lock_guid_hi32();
    struct ir_lock_state mir;
    int has_mir = ir_lock_load_mirror(&mir, guid_hi);
    int rc = -1;
    const char *env_dir = getenv("IRIDIUM_LOCK_DRIVE_DIR");
    if (env_dir && env_dir[0]) {
        rc = ir_lock_load_from_dir(env_dir, guid_hi, st);
    } else if (access("/usr/bin/iridium-vpod", X_OK) == 0) {
        char tmpl[] = "/tmp/iridium-lock-ro-XXXXXX";
        char *dir = mkdtemp(tmpl);
        if (dir) {
            char cmd[256];
            snprintf(cmd, sizeof cmd, "/usr/bin/iridium-vpod mount '%s' ro >/dev/null 2>&1", dir);
            if (system(cmd) == 0) {
                rc = ir_lock_load_from_dir(dir, guid_hi, st);
                snprintf(cmd, sizeof cmd, "/usr/bin/iridium-vpod umount '%s' >/dev/null 2>&1", dir);
                (void)system(cmd);
            }
            rmdir(dir);
        }
    }
    if (rc == 1) {
        snprintf(st->cid, sizeof st->cid, "%s", cid ? cid : "");
        ir_lock_save_mirror(st);
        return 1;
    }
    if (rc == 0) {
        /* Card has iPod_Control/Device with no lock files. If it is the same
         * card as the mirror (or no CID was stored), treat the code as cleared;
         * if a different card was swapped in while locked, keep the mirror. */
        if (!has_mir || !mir.cid[0] || !cid || !cid[0] || strcmp(mir.cid, cid) == 0) {
            memset(st, 0, sizeof *st);
            ir_lock_save_mirror(st);
            return 0;
        }
    }
    if (has_mir) {
        *st = mir;
        return 1;
    }
    memset(st, 0, sizeof *st);
    return 0;
}

IR_LOCK_FN int ir_lock_unlock_persist(struct ir_lock_state *st)
{
    if (!st || !st->has_code)
        return -1;
    uint32_t guid_hi = ir_lock_guid_hi32();
    st->locked = 0;
    ir_lock_encode_32(st->code, guid_hi, st->raw);
    ir_lock_save_mirror(st);
    const char *env_dir = getenv("IRIDIUM_LOCK_DRIVE_DIR");
    if (env_dir && env_dir[0])
        return ir_lock_write_dir(env_dir, st, guid_hi);
    if (access("/usr/bin/iridium-vpod", X_OK) == 0) {
        char tmpl[] = "/tmp/iridium-lock-rw-XXXXXX";
        char *dir = mkdtemp(tmpl);
        if (dir) {
            char cmd[256];
            int rc = -1;
            snprintf(cmd, sizeof cmd, "/usr/bin/iridium-vpod mount '%s' rw >/dev/null 2>&1", dir);
            if (system(cmd) == 0) {
                rc = ir_lock_write_dir(dir, st, guid_hi);
                snprintf(cmd, sizeof cmd, "/usr/bin/iridium-vpod umount '%s' >/dev/null 2>&1", dir);
                (void)system(cmd);
            }
            rmdir(dir);
            return rc;
        }
    }
    return 0;
}

IR_LOCK_FN void ir_lock_clear_after_erase(void)
{
    char path[256];
    ir_lock_mirror_path(path, sizeof path);
    unlink(path);
}

#endif
