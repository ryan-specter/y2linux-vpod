/* Small helpers shared by the vPod Reborn app: files, XML plist reading and
 * cleaning, SHA-256, and running the player's curl/unzip.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vpod.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

char *vpod_read_file(const char *path, size_t *size_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > (64 << 20)) { fclose(f); return NULL; }
    rewind(f);
    char *data = malloc((size_t)n + 1);
    if (!data) { fclose(f); return NULL; }
    size_t got = fread(data, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(data); return NULL; }
    data[got] = 0;
    if (size_out) *size_out = got;
    return data;
}

bool vpod_write_file(const char *path, const void *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, size, f) == size && fflush(f) == 0;
    if (fclose(f) != 0) ok = false;
    return ok;
}

bool vpod_mkdirs(const char *path) {
    char tmp[512];
    if (snprintf(tmp, sizeof tmp, "%s", path) >= (int)sizeof tmp) return false;
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0;
    for (char *s = tmp + 1; *s; s++) {
        if (*s != '/') continue;
        *s = 0;
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
        *s = '/';
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

void vpod_rm_rf(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char child[1024];
                if (snprintf(child, sizeof child, "%s/%s", path, e->d_name) < (int)sizeof child)
                    vpod_rm_rf(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

bool vpod_copy_file(const char *from, const char *to) {
    size_t size = 0;
    char *data = vpod_read_file(from, &size);
    if (!data) return false;
    bool ok = vpod_write_file(to, data, size);
    free(data);
    return ok;
}

/* ---- XML plist reading (enough for Manifest.plist and game manifests) ---- */

static const char *skip_ws(const char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    return s;
}

static bool starts(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* Decode the XML entities of a plist string into out. */
static void copy_entities(const char *s, size_t n, char *out, size_t size) {
    size_t used = 0;
    for (size_t i = 0; i < n && used + 1 < size;) {
        if (s[i] == '&') {
            const char *semi = memchr(s + i, ';', n - i);
            if (semi) {
                size_t len = (size_t)(semi - (s + i));
                char ent[12];
                if (len < sizeof ent) {
                    memcpy(ent, s + i + 1, len);
                    ent[len] = 0;
                    char ch = 0;
                    if (!strcmp(ent, "amp")) ch = '&';
                    else if (!strcmp(ent, "lt")) ch = '<';
                    else if (!strcmp(ent, "gt")) ch = '>';
                    else if (!strcmp(ent, "quot")) ch = '"';
                    else if (!strcmp(ent, "apos")) ch = '\'';
                    if (ch) { out[used++] = ch; i = (size_t)(semi - s) + 1; continue; }
                }
            }
        }
        out[used++] = s[i++];
    }
    out[used] = 0;
}

static bool key_position(const char *xml, const char *key, const char **key_start, const char **value_start) {
    char needle[128];
    if (snprintf(needle, sizeof needle, "<key>%s</key>", key) >= (int)sizeof needle) return false;
    const char *at = strstr(xml, needle);
    if (!at) return false;
    const char *v = skip_ws(at + strlen(needle));
    if (!*v) return false;
    if (key_start) *key_start = at;
    if (value_start) *value_start = v;
    return true;
}

bool plist_get_string(const char *xml, const char *key, char *out, size_t size) {
    const char *v = NULL;
    if (size) out[0] = 0;
    if (!xml || !key_position(xml, key, NULL, &v)) return false;
    if (!starts(v, "<string>")) return false;
    const char *body = v + 8;
    const char *end = strstr(body, "</string>");
    if (!end) return false;
    copy_entities(body, (size_t)(end - body), out, size);
    return true;
}

bool plist_get_bool(const char *xml, const char *key, bool *out) {
    const char *v = NULL;
    if (!xml || !key_position(xml, key, NULL, &v)) return false;
    if (starts(v, "<true")) { if (out) *out = true; return true; }
    if (starts(v, "<false")) { if (out) *out = false; return true; }
    return false;
}

/* The end of the XML element at `s` (just past its closing tag). */
static const char *skip_element(const char *s) {
    if (starts(s, "<!--")) {
        const char *e = strstr(s + 4, "-->");
        return e ? e + 3 : s + strlen(s);
    }
    if (starts(s, "<![CDATA[")) {
        const char *e = strstr(s + 9, "]]>");
        return e ? e + 3 : s + strlen(s);
    }
    if (*s != '<') return s;
    const char *name_start = s + 1;
    if (*name_start == '/') return s + 1;
    const char *p = name_start;
    while (*p && !isspace((unsigned char)*p) && *p != '>' && *p != '/') p++;
    size_t name_len = (size_t)(p - name_start);
    char name[24];
    if (name_len == 0 || name_len >= sizeof name) return s + 1;
    memcpy(name, name_start, name_len);
    name[name_len] = 0;
    /* The end of this element's own tag. */
    const char *gt = strchr(p, '>');
    if (!gt) return s + strlen(s);
    if (gt > s && gt[-1] == '/') return gt + 1;
    int depth = 1;
    const char *cur = gt + 1;
    while (*cur && depth > 0) {
        const char *lt = strchr(cur, '<');
        if (!lt) return cur + strlen(cur);
        if (starts(lt, "<!--")) {
            const char *e = strstr(lt + 4, "-->");
            cur = e ? e + 3 : lt + strlen(lt);
            continue;
        }
        if (starts(lt, "<![CDATA[")) {
            const char *e = strstr(lt + 9, "]]>");
            cur = e ? e + 3 : lt + strlen(lt);
            continue;
        }
        bool closing = lt[1] == '/';
        const char *n = closing ? lt + 2 : lt + 1;
        if (!closing && *n == '?' ) {
            const char *e = strstr(lt + 2, "?>");
            cur = e ? e + 2 : lt + strlen(lt);
            continue;
        }
        const char *np = n;
        while (*np && !isspace((unsigned char)*np) && *np != '>' && *np != '/') np++;
        bool same = (size_t)(np - n) == name_len && strncmp(n, name, name_len) == 0;
        const char *ngt = strchr(np, '>');
        if (!ngt) return cur + strlen(cur);
        if (same) {
            if (closing) depth--;
            else if (ngt[-1] != '/') depth++;
        }
        cur = ngt + 1;
    }
    return cur;
}

/* Make a click-wheel game manifest one the Classic OS can read: drop the keys
 * its reader loses its place at (Digest2, GameMode, Supersede) and clear DRM
 * and Verify for the plain catalog program. Same rules as
 * vpod-install-ctl's _plain_game_manifest. */
static bool out_room(char **out, size_t *capacity, size_t used, size_t need) {
    if (used + need + 1 <= *capacity) return true;
    size_t next = *capacity ? *capacity : 256;
    while (next < used + need + 1) next *= 2;
    char *grown = realloc(*out, next);
    if (!grown) return false;
    *out = grown;
    *capacity = next;
    return true;
}

char *plist_clean_clickwheel_manifest(const char *xml, size_t *out_size) {
    static const char *const drop[] = {"Digest2", "GameMode", "Supersede"};
    size_t capacity = strlen(xml) + 256, used = 0;
    char *out = malloc(capacity);
    if (!out) return NULL;
    const char *p = xml;
    while (*p) {
        const char *key = strstr(p, "<key>");
        if (!key) break;
        const char *name = key + 5;
        const char *name_end = strstr(name, "</key>");
        if (!name_end) break;
        size_t name_len = (size_t)(name_end - name);
        char keyname[64];
        if (name_len >= sizeof keyname) break;
        memcpy(keyname, name, name_len);
        keyname[name_len] = 0;
        const char *value = skip_ws(name_end + 6);
        const char *value_end = (*value == '<') ? skip_element(value) : value;
        if (!value_end || value_end <= value) break;
        size_t keep_to = (size_t)(key - p);
        if (!out_room(&out, &capacity, used, keep_to + (size_t)(value_end - key) + 16)) {
            free(out);
            return NULL;
        }
        memcpy(out + used, p, keep_to);
        used += keep_to;
        bool drop_it = false;
        for (size_t i = 0; i < sizeof drop / sizeof drop[0]; i++)
            if (!strcmp(keyname, drop[i])) drop_it = true;
        if (!drop_it) {
            size_t key_len = (size_t)(value - key);
            memcpy(out + used, key, key_len);
            used += key_len;
            if ((!strcmp(keyname, "DRM") || !strcmp(keyname, "Verify")) && starts(value, "<true")) {
                memcpy(out + used, "<false/>", 8);
                used += 8;
            } else {
                size_t value_len = (size_t)(value_end - value);
                memcpy(out + used, value, value_len);
                used += value_len;
            }
        } else {
            /* Keep the whitespace that followed the dropped value. */
            const char *after = value_end;
            while (*after && isspace((unsigned char)*after)) out[used++] = *after++;
            p = after;
            continue;
        }
        p = value_end;
    }
    size_t rest = strlen(p);
    if (!out_room(&out, &capacity, used, rest)) {
        free(out);
        return NULL;
    }
    memcpy(out + used, p, rest);
    used += rest;
    out[used] = 0;
    if (out_size) *out_size = used;
    return out;
}

/* ---- SHA-256 ---- */

typedef struct {
    uint32_t h[8];
    uint64_t length;
    uint8_t block[64];
    size_t used;
} sha256_ctx;

static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha256_transform(sha256_ctx *c, const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint32_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + ch + sha256_k[i] + w[i];
        uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha256_init(sha256_ctx *c) {
    c->h[0] = 0x6a09e667u; c->h[1] = 0xbb67ae85u; c->h[2] = 0x3c6ef372u; c->h[3] = 0xa54ff53au;
    c->h[4] = 0x510e527fu; c->h[5] = 0x9b05688cu; c->h[6] = 0x1f83d9abu; c->h[7] = 0x5be0cd19u;
    c->length = 0;
    c->used = 0;
}

static void sha256_update(sha256_ctx *c, const uint8_t *data, size_t n) {
    c->length += n;
    while (n) {
        size_t room = 64 - c->used;
        size_t take = n < room ? n : room;
        memcpy(c->block + c->used, data, take);
        c->used += take;
        data += take;
        n -= take;
        if (c->used == 64) {
            sha256_transform(c, c->block);
            c->used = 0;
        }
    }
}

static void sha256_final(sha256_ctx *c, uint8_t out[32]) {
    uint64_t bits = c->length * 8;
    uint8_t pad[72];
    size_t pad_len = 0;
    pad[pad_len++] = 0x80;
    while ((c->used + pad_len) % 64 != 56) pad[pad_len++] = 0;
    for (int i = 7; i >= 0; i--) pad[pad_len++] = (uint8_t)(bits >> (i * 8));
    sha256_update(c, pad, pad_len);
    for (int i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(c->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(c->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(c->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)c->h[i];
    }
}

bool vpod_sha256_file(const char *path, char hex[65]) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    sha256_ctx c;
    sha256_init(&c);
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) sha256_update(&c, buf, n);
    bool bad = ferror(f);
    fclose(f);
    if (bad) return false;
    uint8_t digest[32];
    sha256_final(&c, digest);
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        hex[i * 2] = digits[digest[i] >> 4];
        hex[i * 2 + 1] = digits[digest[i] & 15];
    }
    hex[64] = 0;
    return true;
}

/* ---- External tools (curl, unzip) ---- */

int vpod_spawn_tool(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, 0);
            dup2(devnull, 1);
            if (devnull > 2) close(devnull);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    return (int)pid;
}

int vpod_wait_tool(int pid, int *status) {
    if (pid <= 0) return -1;
    int st = 0;
    for (;;) {
        pid_t got = waitpid((pid_t)pid, &st, 0);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return -1;
        break;
    }
    if (status) *status = st;
    return 0;
}
