/* SPDX-License-Identifier: GPL-3.0-only
 *
 * reprise-assemble: build the RepriseOS OS body on the player from Apple's
 * iPod Classic 2.0.5 OS image and a RepriseOS release's OS recipe.
 *
 *   reprise-assemble RECIPE DATA OSOS OUT
 *   reprise-assemble --files MANIFEST COMPONENT
 *   reprise-assemble --catalog CATALOG     (extensions, or homebrew games and apps)
 *
 * A RepriseOS release does not ship the OS body: it ships a recipe (JSON,
 * format reprise-osos-recipe-v2) and a data blob. The recipe names Apple's
 * decrypted 2.0.5 OS image by size and SHA-256, pins bytes of it ("checks"),
 * and lists the output as runs copied from that image, copied from the data
 * blob, or zero-filled. The result is the release's headed reprise.bin: a
 * 2048-byte header beginning "87021.0" with the body length at offsets 12, 16
 * and 20, then the body. Every vPod image keeps the 2.0.5 image at
 * /data/podium/guest/classic/osos-2.0.5.body, so the player can install or
 * update RepriseOS by itself, with no computer.
 *
 * Inputs: RECIPE and DATA are the release blobs, already checked against the
 * release manifest by the caller; OSOS is the 2.0.5 image. OUT is written only
 * when every check passes (sizes, SHA-256 of OSOS and DATA, the pinned bytes,
 * every run inside its source, the output size and the header). Exit 0 on
 * success, 1 with one "reprise-assemble: why" line on stderr otherwise.
 *
 * It deliberately does not handle recipes that need other Apple files (the
 * loader or firmware modules), PE relocations or FFS checksums: the OS recipe
 * needs none of them, and a recipe that asks for one is refused rather than
 * half-applied. Unknown keys are refused for the same reason, so a newer
 * recipe format fails here instead of producing a different body.
 *
 * --files prints one component of a release manifest (manifest.json, the
 * same file as the release's classic-manifest.json) as "format <name>" and
 * then "<key> <sha256>" lines, so the shell updater on the player, which has
 * no python3, reads the manifest through this parser instead of sed. It
 * exits 1 when the manifest has no such component.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_RECIPE (2u * 1024 * 1024)        /* recipes are small JSON files */
#define MAX_OUTPUT (0x03c00000u - 0x03000000u) /* the OS staging space, 12 MiB */
#define HEADER_BYTES 0x800u                   /* release header before the body */
#define INTERFACE "classic7g-file-v2"

/* Print one reason and exit 1; the updater shows that line. */
__attribute__((noreturn)) static void die(const char *why, const char *what)
{
    fprintf(stderr, "reprise-assemble: %s%s%s\n", why, what ? ": " : "", what ? what : "");
    exit(1);
}

/* ---- SHA-256 (FIPS 180-4) ------------------------------------------------ */

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

/* One 64-byte block into the running state h[8]. */
static void sha256_block(uint32_t h[8], const uint8_t *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
               (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

/* Lower-case hex SHA-256 of buf[0..n) into hex[65]. */
static void sha256_hex(const uint8_t *buf, size_t n, char hex[65])
{
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    size_t whole = n & ~(size_t)63;
    for (size_t i = 0; i < whole; i += 64)
        sha256_block(h, buf + i);
    uint8_t tail[128] = { 0 };
    size_t rest = n - whole;
    memcpy(tail, buf + whole, rest);
    tail[rest] = 0x80;
    size_t len = rest + 9 <= 64 ? 64 : 128;   /* room for the 0x80 and the bit count */
    uint64_t bits = (uint64_t)n * 8;
    for (int i = 0; i < 8; i++)
        tail[len - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t i = 0; i < len; i += 64)
        sha256_block(h, tail + i);
    for (int i = 0; i < 8; i++)
        sprintf(hex + 8 * i, "%08x", h[i]);
}

/* ---- a small JSON reader --------------------------------------------------
 * Enough for a recipe: objects, arrays, strings without escapes, non-negative
 * integers, true/false/null. Anything else fails closed. Nodes live in one
 * array; children are linked through `next`. */

enum { J_OBJ, J_ARR, J_STR, J_NUM, J_LIT };
struct jnode {
    int type;
    int key;          /* the key's string node in an object, else -1 */
    int child, next;  /* first child, next sibling, -1 when none */
    const char *s;    /* string bytes (not terminated) */
    size_t n;         /* string length */
    unsigned long long num;
};
static struct jnode *jn;
static int jcount, jmax;
static const char *jp, *jend;
static int jescapes;            /* accept escapes in strings (the catalog's texts); recipes have none */

static void jskip(void)
{
    while (jp < jend && (*jp == ' ' || *jp == '\n' || *jp == '\r' || *jp == '\t'))
        jp++;
}

static int jnew(int type)
{
    if (jcount >= jmax)
        die("recipe has too many values", NULL);
    jn[jcount] = (struct jnode){ .type = type, .key = -1, .child = -1, .next = -1 };
    return jcount++;
}

static int jvalue(int depth);

/* A string: returns its node, pointing into the recipe buffer. */
static int jstring(void)
{
    if (jp >= jend || *jp != '"')
        die("recipe is not valid JSON", "string expected");
    const char *s = ++jp;
    while (jp < jend && *jp != '"') {
        if (jescapes && *jp == '\\' && jp + 1 < jend)
            jp++;                       /* kept as written; plain() refuses such a value */
        else if (*jp == '\\' || (unsigned char)*jp < 0x20)
            die("recipe string uses an escape this tool does not read", NULL);
        jp++;
    }
    if (jp >= jend)
        die("recipe is not valid JSON", "unterminated string");
    int i = jnew(J_STR);
    jn[i].s = s;
    jn[i].n = (size_t)(jp - s);
    jp++;
    return i;
}

/* An object or array: parse members until the closing bracket. */
static int jcontainer(int depth, int is_obj)
{
    int node = jnew(is_obj ? J_OBJ : J_ARR), last = -1;
    char close = is_obj ? '}' : ']';
    jp++;
    jskip();
    if (jp < jend && *jp == close) {
        jp++;
        return node;
    }
    for (;;) {
        int key = -1;
        if (is_obj) {
            jskip();
            key = jstring();
            jskip();
            if (jp >= jend || *jp != ':')
                die("recipe is not valid JSON", "':' expected");
            jp++;
        }
        int v = jvalue(depth + 1);
        jn[v].key = key;
        if (last < 0)
            jn[node].child = v;
        else
            jn[last].next = v;
        last = v;
        jskip();
        if (jp < jend && *jp == ',') {
            jp++;
            continue;
        }
        if (jp < jend && *jp == close) {
            jp++;
            return node;
        }
        die("recipe is not valid JSON", "',' or closing bracket expected");
    }
}

static int jvalue(int depth)
{
    if (depth > 16)
        die("recipe nests too deeply", NULL);
    jskip();
    if (jp >= jend)
        die("recipe is not valid JSON", "value expected");
    if (*jp == '{' || *jp == '[')
        return jcontainer(depth, *jp == '{');
    if (*jp == '"')
        return jstring();
    if (*jp >= '0' && *jp <= '9') {
        int i = jnew(J_NUM);
        unsigned long long v = 0;
        while (jp < jend && *jp >= '0' && *jp <= '9') {
            if (v > (1ull << 40))
                die("recipe number out of range", NULL);
            v = v * 10 + (unsigned)(*jp++ - '0');
        }
        if (jp < jend && (*jp == '.' || *jp == 'e' || *jp == 'E'))
            die("recipe number is not a whole number", NULL);
        jn[i].num = v;
        return i;
    }
    static const char *lits[] = { "true", "false", "null" };
    for (int k = 0; k < 3; k++) {
        size_t l = strlen(lits[k]);
        if ((size_t)(jend - jp) >= l && memcmp(jp, lits[k], l) == 0) {
            jp += l;
            int i = jnew(J_LIT);
            jn[i].num = (unsigned)k;    /* 0 true, 1 false, 2 null */
            return i;
        }
    }
    die("recipe is not valid JSON", "unexpected value");
}

static int jis(int i, const char *s)
{
    return i >= 0 && jn[i].type == J_STR && jn[i].n == strlen(s) && memcmp(jn[i].s, s, jn[i].n) == 0;
}

/* The member of object `obj` named `key`, or -1. */
static int jget(int obj, const char *key)
{
    for (int c = jn[obj].child; c >= 0; c = jn[c].next)
        if (jis(jn[c].key, key))
            return c;
    return -1;
}

/* Refuse an object holding any key outside the NULL-terminated list. */
static void jonly(int obj, const char *what, const char *const *keys)
{
    for (int c = jn[obj].child; c >= 0; c = jn[c].next) {
        int ok = 0;
        for (const char *const *k = keys; *k; k++)
            ok |= jis(jn[c].key, *k);
        if (!ok)
            die("recipe has a field this tool does not know", what);
    }
}

static int jobj(int parent, const char *key)
{
    int i = jget(parent, key);
    if (i < 0 || jn[i].type != J_OBJ)
        die("recipe field missing or not an object", key);
    return i;
}

static unsigned long long jnum(int parent, const char *key)
{
    int i = jget(parent, key);
    if (i < 0 || jn[i].type != J_NUM)
        die("recipe field missing or not a number", key);
    return jn[i].num;
}

/* ---- the assembly --------------------------------------------------------- */

/* Read a whole file of at most `max` bytes. */
static uint8_t *slurp(const char *path, size_t max, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        die(strerror(errno), path);
    uint8_t *buf = malloc(max + 1);
    if (!buf)
        die("out of memory", NULL);
    size_t n = fread(buf, 1, max + 1, f);
    if (ferror(f))
        die("cannot read", path);
    fclose(f);
    if (n > max)
        die("file is larger than any recipe allows", path);
    *len = n;
    return buf;
}

/* Check a {bytes, sha256} fingerprint against a buffer. */
static void fingerprint(int fp, const char *what, const uint8_t *buf, size_t len)
{
    static const char *const keys[] = { "bytes", "sha256", NULL };
    jonly(fp, what, keys);
    int h = jget(fp, "sha256");
    char hex[65];
    if (h < 0 || jn[h].type != J_STR || jn[h].n != 64)
        die("recipe fingerprint has no SHA-256", what);
    if (jnum(fp, "bytes") != len)
        die("size does not match the recipe", what);
    sha256_hex(buf, len, hex);
    if (memcmp(hex, jn[h].s, 64) != 0)
        die("SHA-256 does not match the recipe", what);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Parse a whole JSON file that must be one object; returns its node. */
static int parse_object(const char *path, const char *what)
{
    size_t len;
    const uint8_t *buf = slurp(path, MAX_RECIPE, &len);
    jmax = (int)(len / 2 + 16);
    jn = calloc((size_t)jmax, sizeof *jn);
    if (!jn)
        die("out of memory", NULL);
    jp = (const char *)buf;
    jend = jp + len;
    int top = jvalue(0);
    jskip();
    if (jp != jend || jn[top].type != J_OBJ)
        die("not one JSON object", what);
    return top;
}

/* --files: print the format and the files of one manifest component. */
static int print_component(const char *manifest, const char *name)
{
    int top = parse_object(manifest, "the release manifest");
    int comps = jobj(top, "components");
    int comp = jget(comps, name);
    if (comp < 0 || jn[comp].type != J_OBJ)
        die("the release has no component", name);
    int fmt = jget(comp, "format");
    if (fmt < 0 || jn[fmt].type != J_STR)
        die("manifest component has no format", name);
    printf("format %.*s\n", (int)jn[fmt].n, jn[fmt].s);
    int files = jobj(comp, "files");
    for (int c = jn[files].child; c >= 0; c = jn[c].next) {
        int k = jn[c].key;
        /* The key and digest go into shell variables and file names: only
         * lower-case hex digests and plain key names are passed on. */
        if (jn[c].type != J_STR || jn[c].n != 64 ||
            strspn(jn[c].s, "0123456789abcdef") < 64 || jn[k].n == 0 || jn[k].n > 64 ||
            strspn(jn[k].s, "abcdefghijklmnopqrstuvwxyz0123456789_-") < jn[k].n)
            die("manifest file entry is not a name and a SHA-256", name);
        printf("%.*s %.64s\n", (int)jn[k].n, jn[k].s, jn[c].s);
    }
    return 0;
}

/* The string member `key` of `obj` when it holds only characters from
 * `allowed`, else "". The values go into shell variables, file names and
 * addresses, so nothing else is passed on. */
static const char *plain(int obj, const char *key, const char *allowed, char *out, size_t size)
{
    int i = jget(obj, key);
    out[0] = 0;
    if (i >= 0 && jn[i].type == J_STR && jn[i].n && jn[i].n < size &&
        strspn(jn[i].s, allowed) >= jn[i].n) {
        memcpy(out, jn[i].s, jn[i].n);
        out[jn[i].n] = 0;
    }
    return out;
}

#define LOWER "abcdefghijklmnopqrstuvwxyz0123456789-"
#define UPPER "ABCDEFGHIJKLMNOPQRSTUVWXYZ"

/* Print the string member `key` of `obj` for people to read: JSON escapes
 * resolved, line breaks and tabs as spaces, nothing when it is no string. */
static void print_text(int obj, const char *key)
{
    int i = jget(obj, key);
    if (i < 0 || jn[i].type != J_STR)
        return;
    for (const char *c = jn[i].s, *e = c + jn[i].n; c < e; ) {
        unsigned long u = (unsigned char)*c++;
        int coded = 0;
        if (u == '\\' && c < e) {
            u = (unsigned char)*c++;
            if (u == 'u' && e - c >= 4) {
                char hex[5] = { c[0], c[1], c[2], c[3], 0 };
                u = strtoul(hex, NULL, 16);
                coded = 1;
                c += 4;
            } else if (u != '"' && u != '\\' && u != '/') {
                u = ' ';
            }
        }
        if (u >= 0xd800 && u < 0xe000)
            continue;                   /* half of an emoji: the iPod's font has none */
        if (!coded || u < 0x80)
            putchar(u < 0x20 ? ' ' : (int)u);
        else if (u < 0x800)
            printf("%c%c", (int)(0xc0 | u >> 6), (int)(0x80 | (u & 63)));
        else
            printf("%c%c%c", (int)(0xe0 | u >> 12), (int)(0x80 | (u >> 6 & 63)), (int)(0x80 | (u & 63)));
    }
}

/* --catalog on the homebrew catalog (games and apps, schema 1): kind, id, name,
 * version, SHA-256, size, address, author, description and the controls, tabs
 * between them, one line for every entry that has a package. */
static int print_homebrew(int list)
{
    for (int e = jn[list].type == J_ARR ? jn[list].child : -1; e >= 0; e = jn[e].next) {
        char kind[8], id[64], name[64], ver[32], sha[72], url[256], repo[96];
        int pkg = jn[e].type == J_OBJ ? jget(e, "package") : -1;
        if (pkg < 0 || jn[pkg].type != J_OBJ ||
            (strcmp(plain(e, "kind", LOWER, kind, sizeof kind), "game") != 0 && strcmp(kind, "app") != 0) ||
            !plain(e, "id", LOWER UPPER "_", id, sizeof id)[0] ||
            !plain(e, "version", LOWER ".", ver, sizeof ver)[0] ||
            strlen(plain(pkg, "sha256", "0123456789abcdef", sha, sizeof sha)) != 64 ||
            strncmp(plain(pkg, "url", LOWER UPPER ":/._", url, sizeof url), "https://", 8) != 0 || strstr(url, ".."))
            continue;
        if (!plain(e, "name", LOWER UPPER " &+/().,:!'", name, sizeof name)[0])
            memcpy(name, id, sizeof name);
        plain(e, "repo", LOWER UPPER "/._", repo, sizeof repo);
        repo[strcspn(repo, "/")] = 0;   /* "RepriseOS/homebrew": the author is the owner of the repository */
        printf("%s\t%s\t%s\t%s\t%s\t%llu\t%s\t%s\t", kind, id, name, ver, sha, jnum(pkg, "size"), url, repo);
        print_text(e, "description");
        putchar('\t');
        int how = jget(e, "controls");
        for (int q = how >= 0 && jn[how].type == J_ARR ? jn[how].child : -1, n = 0; q >= 0; q = jn[q].next) {
            if (jn[q].type != J_OBJ)
                continue;
            printf("%s", n++ ? " " : "");
            print_text(q, "input");
            printf(": ");
            print_text(q, "action");
        }
        putchar('\n');
    }
    return 0;
}

/* --catalog: one line per extension of the RepriseOS catalog with its newest
 * stable release for the 2.0.5 OS: id, name, version, SHA-256, size, address
 * and the ids it requires, separated by tabs. The catalog lists releases
 * newest first and holds none that no published RepriseOS can run. An entry
 * with anything unexpected in it is left out. */
static int print_catalog(const char *path, int with_linux)
{
    jescapes = 1;
    int top = parse_object(path, "the extension catalog");
    int list = jget(top, "extensions");
    if (list < 0 && jget(top, "entries") >= 0)
        return print_homebrew(jget(top, "entries"));
    if (list < 0 || jn[list].type != J_ARR)
        die("no extension list in", path);
    for (int e = jn[list].child; e >= 0; e = jn[e].next) {
        char id[64], name[64], ver[32], fw[16], sha[72], url[256], req[64];
        int rels = jn[e].type == J_OBJ ? jget(e, "releases") : -1;
        if (rels < 0 || jn[rels].type != J_ARR || !plain(e, "id", LOWER, id, sizeof id)[0])
            continue;
        if (!plain(e, "name", LOWER UPPER " &+/().,", name, sizeof name)[0])
            memcpy(name, id, sizeof name);
        for (int r = jn[rels].child; r >= 0; r = jn[r].next) {
            if (jn[r].type != J_OBJ)
                continue;
            int pre = jget(r, "prerelease"), pkg = jget(r, "package"), needs = jget(r, "requires");
            if ((pre >= 0 && jn[pre].type == J_LIT && jn[pre].num == 0) ||
                pkg < 0 || jn[pkg].type != J_OBJ ||
                strcmp(plain(r, "firmware_id", LOWER, fw, sizeof fw), "660eb6ff") != 0 ||
                !plain(r, "version", LOWER ".", ver, sizeof ver)[0] ||
                strlen(plain(pkg, "sha256", "0123456789abcdef", sha, sizeof sha)) != 64 ||
                !plain(pkg, "url", LOWER UPPER "/._", url, sizeof url)[0] || strstr(url, ".."))
                continue;
            printf("%s\t%s\t%s\t%s\t%llu\t%s\t", id, name, ver, sha, jnum(pkg, "size"), url);
            int comma = 0;
            for (int q = needs >= 0 && jn[needs].type == J_ARR ? jn[needs].child : -1; q >= 0; q = jn[q].next)
                if (jn[q].type == J_STR && jn[q].n && jn[q].n < sizeof req &&
                    strspn(jn[q].s, LOWER) >= jn[q].n)
                    printf("%s%.*s", comma++ ? "," : "", (int)jn[q].n, jn[q].s);
            if (with_linux) {
                /* Our own catalog can name a Linux payload (root tar.gz) beside
                 * the RepriseOS package: linux_url, linux_sha256, linux_size. */
                char lurl[256] = "", lsha[72] = "";
                unsigned long long lsize = 0;
                int lin = jget(r, "linux");
                if (lin >= 0 && jn[lin].type == J_OBJ &&
                    strlen(plain(lin, "sha256", "0123456789abcdef", lsha, sizeof lsha)) == 64 &&
                    plain(lin, "url", LOWER UPPER "/._", lurl, sizeof lurl)[0] && !strstr(lurl, ".."))
                    lsize = jnum(lin, "size");
                else
                    lurl[0] = lsha[0] = 0;
                printf("\t%s\t%s\t%llu", lurl, lsha, lsize);
            }
            printf("\n");
            break;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[1], "--files") == 0)
        return print_component(argv[2], argv[3]);
    if (argc == 3 && strcmp(argv[1], "--catalog") == 0)
        return print_catalog(argv[2], 0);
    if (argc == 3 && strcmp(argv[1], "--own-catalog") == 0)
        return print_catalog(argv[2], 1);
    if (argc != 5) {
        fprintf(stderr, "usage: reprise-assemble RECIPE DATA OSOS OUT\n"
                        "       reprise-assemble --files MANIFEST COMPONENT\n"
                        "       reprise-assemble --catalog CATALOG\n"
                        "       reprise-assemble --own-catalog CATALOG\n");
        return 2;
    }
    size_t dlen, olen;
    int top = parse_object(argv[1], "recipe");
    uint8_t *data = slurp(argv[2], MAX_OUTPUT, &dlen);
    uint8_t *osos = slurp(argv[3], MAX_OUTPUT, &olen);

    static const char *const top_keys[] = { "schema", "interface", "inputs", "output", "data",
                                            "checks", "relocations", "ffs_checksums",
                                            "segments", NULL };
    jonly(top, "recipe", top_keys);
    if (jnum(top, "schema") != 2 || !jis(jget(top, "interface"), INTERFACE))
        die("unsupported recipe", "schema 2 and " INTERFACE " expected");

    /* Only the 2.0.5 OS image: the player keeps no other Apple file. */
    int inputs = jobj(top, "inputs");
    static const char *const input_keys[] = { "osos", NULL };
    jonly(inputs, "inputs other than the 2.0.5 OS image", input_keys);
    fingerprint(jobj(inputs, "osos"), "the 2.0.5 OS image", osos, olen);
    fingerprint(jobj(top, "data"), "the release data", data, dlen);

    int out_obj = jobj(top, "output");
    static const char *const out_keys[] = { "bytes", NULL };
    jonly(out_obj, "output", out_keys);
    unsigned long long total = jnum(out_obj, "bytes");
    if (total <= HEADER_BYTES || total > MAX_OUTPUT)
        die("recipe output size is out of range", NULL);

    int rel = jget(top, "relocations");
    if (rel >= 0 && (jn[rel].type != J_OBJ || jn[rel].child >= 0))
        die("recipe needs relocations, which an OS recipe never does", NULL);
    int ffs = jget(top, "ffs_checksums");
    if (ffs >= 0 && (jn[ffs].type != J_ARR || jn[ffs].child >= 0))
        die("recipe needs FFS checksums, which an OS recipe never does", NULL);

    /* Pinned bytes of the OS image. */
    int checks = jget(top, "checks");
    if (checks >= 0) {
        if (jn[checks].type != J_ARR)
            die("recipe checks are not a list", NULL);
        static const char *const check_keys[] = { "name", "offset", "hex", NULL };
        for (int c = jn[checks].child; c >= 0; c = jn[c].next) {
            if (jn[c].type != J_OBJ)
                die("recipe check is not an object", NULL);
            jonly(c, "check", check_keys);
            int hex = jget(c, "hex");
            if (!jis(jget(c, "name"), "osos") || hex < 0 || jn[hex].type != J_STR ||
                jn[hex].n == 0 || jn[hex].n % 2)
                die("invalid recipe check", NULL);
            unsigned long long off = jnum(c, "offset"), n = jn[hex].n / 2;
            if (off > olen || n > olen - off)
                die("recipe check outside the OS image", NULL);
            for (unsigned long long i = 0; i < n; i++) {
                unsigned v;
                char pair[3] = { jn[hex].s[2 * i], jn[hex].s[2 * i + 1], 0 };
                if (!strchr("0123456789abcdefABCDEF", pair[0]) ||
                    !strchr("0123456789abcdefABCDEF", pair[1]) || sscanf(pair, "%2x", &v) != 1)
                    die("invalid recipe check", NULL);
                if (osos[off + i] != v) {
                    char at[32];
                    snprintf(at, sizeof at, "%#llx", off + i);
                    die("the 2.0.5 OS image differs from what the recipe expects at", at);
                }
            }
        }
    }

    /* The runs. */
    int segs = jget(top, "segments");
    if (segs < 0 || jn[segs].type != J_ARR || jn[segs].child < 0)
        die("recipe has no segments", NULL);
    uint8_t *out = malloc((size_t)total);
    if (!out)
        die("out of memory", NULL);
    size_t at = 0;
    for (int s = jn[segs].child; s >= 0; s = jn[s].next) {
        if (jn[s].type != J_OBJ)
            die("recipe segment is not an object", NULL);
        int kind = jget(s, "kind");
        unsigned long long n = jnum(s, "bytes");
        if (n == 0 || n > total - at)
            die("recipe exceeds its output size", NULL);
        if (jis(kind, "zero")) {
            static const char *const k[] = { "kind", "bytes", NULL };
            jonly(s, "zero segment", k);
            memset(out + at, 0, (size_t)n);
        } else if (jis(kind, "input") || jis(kind, "data")) {
            int from_input = jis(kind, "input");
            static const char *const ki[] = { "kind", "name", "offset", "bytes", NULL };
            static const char *const kd[] = { "kind", "offset", "bytes", NULL };
            jonly(s, from_input ? "input segment" : "data segment", from_input ? ki : kd);
            if (from_input && !jis(jget(s, "name"), "osos"))
                die("recipe segment uses an input other than the 2.0.5 OS image", NULL);
            const uint8_t *src = from_input ? osos : data;
            size_t srclen = from_input ? olen : dlen;
            unsigned long long off = jnum(s, "offset");
            if (off > srclen || n > srclen - off)
                die("recipe segment outside its source", NULL);
            memcpy(out + at, src + off, (size_t)n);
        } else {
            die("recipe segment of an unknown kind", NULL);
        }
        at += (size_t)n;
    }
    if (at != total)
        die("recipe output size mismatch", NULL);

    /* The release file: "87021.0" and the body length three times. */
    if (memcmp(out, "87021.0", 7) != 0 || le32(out + 12) != total - HEADER_BYTES ||
        le32(out + 16) != total - HEADER_BYTES || le32(out + 20) != total - HEADER_BYTES)
        die("assembled file has no RepriseOS release header", NULL);

    FILE *f = fopen(argv[4], "wb");
    if (!f)
        die(strerror(errno), argv[4]);
    if (fwrite(out, 1, (size_t)total, f) != total || fflush(f) != 0 || fsync(fileno(f)) != 0 ||
        fclose(f) != 0)
        die("cannot write", argv[4]);
    char hex[65];
    sha256_hex(out, (size_t)total, hex);
    printf("%s  %llu bytes  %s\n", hex, total, argv[4]);
    return 0;
}
