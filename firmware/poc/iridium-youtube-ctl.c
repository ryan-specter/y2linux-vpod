/*
 * iridium-youtube-ctl: YouTube auth, search, playlists, and M4A download helper.
 *
 * Designed for Y2Linux where only curl and CA certificates are present (no
 * ffmpeg CLI or encoder libraries are installed on the root image). It talks
 * directly to YouTube's InnerTube endpoints and Google's TV device OAuth flow,
 * enriches metadata/cover art via public iTunes Search (best-effort), packs
 * fragmented AAC-LC MP4 streams into progressive iTunes-style .m4a files
 * with embedded metadata + JPEG cover art in pure C, and triggers
 * iridium-library sync so downloaded tracks appear across iPod RetailOS,
 * Rockbox, Reborn, Desktop Rhythmbox, and iTunes.
 *
 * Verbs:
 *   auth-state                              -> signed_in\t0|1\tNAME\tHANDLE
 *   auth-begin                              -> code\tUSER_CODE\tURL\tINT\tEXP
 *   auth-poll                               -> pending | slow_down | ok\tNAME\tHANDLE | error\tWHY
 *   auth-logout                             -> ok
 *   search QUERY [brief]                    -> lines of VID\tDUR\tTITLE\tARTIST\tALBUM\tTHUMB
 *   playlists                               -> lines of PID\tCOUNT\tTITLE
 *   playlist PLAYLIST_ID [brief]            -> lines of VID\tDUR\tTITLE\tARTIST\tALBUM\tTHUMB
 *   download VID TITLE ARTIST ALBUM THUMB   -> ok\tDEST_PATH
 *   queue VID TITLE ARTIST                  -> ok\tqueued (library watcher owns it)
 *
 * With "brief" a line ends after ALBUM: a guest's answer is 8 KB at most, and
 * cover addresses are most of it. A download without ALBUM or THUMB takes them
 * from the last list that showed the song.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define STATE_DIR_DEFAULT "/data/iridium"
#define LIBRARY_TOOL "/usr/bin/iridium-library"
#define MAX_HTTP_BYTES (24u * 1024u * 1024u)
#define MAX_MEDIA_BYTES (96u * 1024u * 1024u)

static const char *UA_WEB =
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/134.0.0.0 Safari/537.36";
static const char *UA_COBALT =
    "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version";
static const char *UA_TV =
    "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/25.lts.30.1034943-gold "
    "(unlike Gecko), Unknown_TV_Unknown_0/Unknown (Unknown, Unknown)";
static const char *UA_IOS =
    "com.google.ios.youtube/20.10.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)";
static const char *UA_VR =
    "com.google.android.apps.youtube.vr.oculus/1.60.19 "
    "(Linux; U; Android 12L; eureka-user Build/SQ3A.220605.009.A1) gzip";
static const char *UA_VISION =
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 "
    "(KHTML, like Gecko) Version/26.0 Safari/605.1.15";
static const char *OAUTH_SCOPE =
    "http://gdata.youtube.com https://www.googleapis.com/auth/youtube-paid-content";

/* ------------------------------------------------------------------ */
/* Growable byte buffer and tiny string helpers                        */
/* ------------------------------------------------------------------ */

struct sbuf {
    char *p;
    size_t n, cap;
};

/* Append n bytes from data to b, growing as needed. */
static void sb_put(struct sbuf *b, const void *data, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t nc = (b->n + n + 1) * 2 + 1024;
        char *np = realloc(b->p, nc);
        if (!np) { fprintf(stderr, "iridium-youtube-ctl: out of memory\n"); exit(1); }
        b->p = np;
        b->cap = nc;
    }
    if (n) memcpy(b->p + b->n, data, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void sb_str(struct sbuf *b, const char *s) { sb_put(b, s, strlen(s)); }
static void sb_ch(struct sbuf *b, char c) { sb_put(b, &c, 1); }

/* Append UTF-8 string encoded as a JSON string literal (with quotes). */
static void sb_json_str(struct sbuf *b, const char *s)
{
    sb_ch(b, '"');
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"') sb_str(b, "\\\"");
        else if (*p == '\\') sb_str(b, "\\\\");
        else if (*p == '\n') sb_str(b, "\\n");
        else if (*p == '\r') sb_str(b, "\\r");
        else if (*p == '\t') sb_str(b, "\\t");
        else if (*p < 0x20) {
            char esc[8];
            snprintf(esc, sizeof(esc), "\\u%04x", *p);
            sb_str(b, esc);
        } else {
            sb_ch(b, (char)*p);
        }
    }
    sb_ch(b, '"');
}

/* Strip tabs, CR, LF into single spaces so TSV lines stay intact. */
static void clean_tsv(const char *src, char *dst, size_t size)
{
    size_t o = 0;
    int prev_sp = 1;
    if (!src) { dst[0] = 0; return; }
    for (; *src && o + 1 < size; src++) {
        unsigned char c = (unsigned char)*src;
        if (c == '\t' || c == '\r' || c == '\n' || c < 0x20)
            c = ' ';
        if (c == ' ') {
            if (prev_sp) continue;
            prev_sp = 1;
        } else {
            prev_sp = 0;
        }
        dst[o++] = (char)c;
    }
    while (o && dst[o - 1] == ' ') o--;
    dst[o] = 0;
}

/* Percent-encode s for URL query parameters. */
static void url_encode(struct sbuf *b, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~')
            sb_ch(b, (char)*p);
        else if (*p == ' ')
            sb_ch(b, '+');
        else {
            sb_ch(b, '%');
            sb_ch(b, hex[*p >> 4]);
            sb_ch(b, hex[*p & 15]);
        }
    }
}

/* Read an entire file (bounded by max_bytes); returns NULL if absent/too big. */
static char *read_file_all(const char *path, size_t max_bytes, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size < 0 || (size_t)st.st_size > max_bytes) {
        fclose(f);
        return NULL;
    }
    size_t sz = (size_t)st.st_size;
    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = sz ? fread(buf, 1, sz, f) : 0;
    fclose(f);
    buf[got] = 0;
    if (out_len) *out_len = got;
    return buf;
}

/* Atomically write the n parts, one after the other, to path with mode (e.g.
 * 0600 for tokens). */
static int write_parts_atomic(const char *path, const struct iovec *part, size_t n, mode_t mode)
{
    char tmp[1200];
    snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", path, (long)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return -1;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = part[i].iov_base;
        size_t done = 0;
        while (done < part[i].iov_len) {
            ssize_t w = write(fd, p + done, part[i].iov_len - done);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { close(fd); unlink(tmp); return -1; }
            done += (size_t)w;
        }
    }
    int failed = fchmod(fd, mode) != 0 || fsync(fd) != 0;
    if (close(fd) != 0 || failed) { unlink(tmp); return -1; }
    if (rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* The same for one buffer. */
static int write_file_atomic(const char *path, const void *buf, size_t len, mode_t mode)
{
    struct iovec one = { (void *)buf, len };
    return write_parts_atomic(path, &one, 1, mode);
}

/* Map a whole file for reading, or return NULL. A download lies in /tmp, which
 * is memory already: reading it in would take that memory twice. */
static const uint8_t *map_file(const char *path, size_t *len)
{
    struct stat st;
    void *at = MAP_FAILED;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0) {
        *len = (size_t)st.st_size;
        at = mmap(NULL, *len, PROT_READ, MAP_SHARED, fd, 0);
    }
    if (fd >= 0) close(fd);
    return at == MAP_FAILED ? NULL : at;
}


static void mkdir_p(const char *dir)
{
    char path[1024];
    size_t n = strlen(dir);
    if (!n || n >= sizeof(path)) return;
    memcpy(path, dir, n + 1);
    for (char *p = path + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        mkdir(path, 0755);
        *p = '/';
    }
    mkdir(path, 0755);
}

static const char *state_dir(void)
{
    const char *e = getenv("IRIDIUM_YT_STATE_DIR");
    return (e && e[0]) ? e : STATE_DIR_DEFAULT;
}

/* Writable temporary directory: respects TMPDIR on macOS/Linux hosts, falls
 * back to /tmp on the Y2 where TMPDIR is unset. */
static const char *temp_dir(void)
{
    const char *e = getenv("TMPDIR");
    return (e && e[0]) ? e : "/tmp";
}

/* Keep a second copy in .iridium-originals/Music/YTMusic so the library can
 * restore a download after a computer sync removes it. On by default; an
 * owner can turn it off so no extra copy is kept. */
static void keep_file(char *out, size_t n)
{
    snprintf(out, n, "%s/ytmusic/keep-originals", state_dir());
}

static int keep_originals(void)
{
    char path[600];
    keep_file(path, sizeof path);
    char *raw = read_file_all(path, 32, NULL);
    int keep = !raw || raw[0] != '0';
    free(raw);
    return keep;
}

static int set_keep_originals(int on)
{
    char path[600], dir[600];
    snprintf(dir, sizeof dir, "%s/ytmusic", state_dir());
    mkdir_p(dir);
    keep_file(path, sizeof path);
    return write_file_atomic(path, on ? "1\n" : "0\n", 2, 0644);
}

/* ------------------------------------------------------------------ */
/* Minimal recursive-descent JSON DOM parser                           */
/* ------------------------------------------------------------------ */

enum jtype { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };

struct jv {
    enum jtype type;
    int bval;
    double dval;
    char *sval;
    struct jv **items;
    char **keys;
    size_t len, cap;
};

static struct jv *jv_new(enum jtype t)
{
    struct jv *v = calloc(1, sizeof(*v));
    if (!v) exit(1);
    v->type = t;
    return v;
}

static void jv_free(struct jv *v)
{
    if (!v) return;
    free(v->sval);
    for (size_t i = 0; i < v->len; i++) {
        if (v->keys) free(v->keys[i]);
        jv_free(v->items[i]);
    }
    free(v->items);
    free(v->keys);
    free(v);
}

static void skip_ws(const char **p)
{
    while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n') (*p)++;
}

static char *parse_jstr(const char **p)
{
    if (**p != '"') return NULL;
    (*p)++;
    struct sbuf b = { 0 };
    while (**p && **p != '"') {
        unsigned char c = (unsigned char)*(*p)++;
        if (c == '\\') {
            char e = *(*p)++;
            if (!e) break;
            switch (e) {
            case '"': case '\\': case '/': sb_ch(&b, e); break;
            case 'b': sb_ch(&b, '\b'); break;
            case 'f': sb_ch(&b, '\f'); break;
            case 'n': sb_ch(&b, '\n'); break;
            case 'r': sb_ch(&b, '\r'); break;
            case 't': sb_ch(&b, '\t'); break;
            case 'u': {
                unsigned int cp = 0;
                for (int i = 0; i < 4 && isxdigit((unsigned char)(*p)[0]); i++) {
                    char h = *(*p)++;
                    cp = cp * 16 + (unsigned int)(isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10);
                }
                if (cp >= 0xd800 && cp <= 0xdbff && (*p)[0] == '\\' && (*p)[1] == 'u') {
                    *p += 2;
                    unsigned int lo = 0;
                    for (int i = 0; i < 4 && isxdigit((unsigned char)(*p)[0]); i++) {
                        char h = *(*p)++;
                        lo = lo * 16 + (unsigned int)(isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10);
                    }
                    if (lo >= 0xdc00 && lo <= 0xdfff)
                        cp = 0x10000u + ((cp - 0xd800u) << 10) + (lo - 0xdc00u);
                }
                if (cp < 0x80) sb_ch(&b, (char)cp);
                else if (cp < 0x800) {
                    sb_ch(&b, (char)(0xc0 | (cp >> 6)));
                    sb_ch(&b, (char)(0x80 | (cp & 0x3f)));
                } else if (cp < 0x10000) {
                    sb_ch(&b, (char)(0xe0 | (cp >> 12)));
                    sb_ch(&b, (char)(0x80 | ((cp >> 6) & 0x3f)));
                    sb_ch(&b, (char)(0x80 | (cp & 0x3f)));
                } else {
                    sb_ch(&b, (char)(0xf0 | (cp >> 18)));
                    sb_ch(&b, (char)(0x80 | ((cp >> 12) & 0x3f)));
                    sb_ch(&b, (char)(0x80 | ((cp >> 6) & 0x3f)));
                    sb_ch(&b, (char)(0x80 | (cp & 0x3f)));
                }
                break;
            }
            default: sb_ch(&b, e); break;
            }
        } else {
            sb_ch(&b, (char)c);
        }
    }
    if (**p == '"') (*p)++;
    if (!b.p) sb_str(&b, "");
    return b.p;
}

static struct jv *parse_jval(const char **p, int depth)
{
    if (depth > 96) return NULL;
    skip_ws(p);
    char c = **p;
    if (!c) return NULL;
    if (c == '"') {
        struct jv *v = jv_new(J_STR);
        v->sval = parse_jstr(p);
        return v;
    }
    if (c == '{') {
        (*p)++;
        struct jv *v = jv_new(J_OBJ);
        skip_ws(p);
        if (**p == '}') { (*p)++; return v; }
        while (**p) {
            skip_ws(p);
            char *k = parse_jstr(p);
            if (!k) { jv_free(v); return NULL; }
            skip_ws(p);
            if (**p != ':') { free(k); jv_free(v); return NULL; }
            (*p)++;
            struct jv *val = parse_jval(p, depth + 1);
            if (!val) { free(k); jv_free(v); return NULL; }
            if (v->len == v->cap) {
                v->cap = v->cap ? v->cap * 2 : 8;
                v->keys = realloc(v->keys, v->cap * sizeof(char *));
                v->items = realloc(v->items, v->cap * sizeof(struct jv *));
            }
            v->keys[v->len] = k;
            v->items[v->len] = val;
            v->len++;
            skip_ws(p);
            if (**p == ',') { (*p)++; continue; }
            if (**p == '}') { (*p)++; break; }
            jv_free(v);
            return NULL;
        }
        return v;
    }
    if (c == '[') {
        (*p)++;
        struct jv *v = jv_new(J_ARR);
        skip_ws(p);
        if (**p == ']') { (*p)++; return v; }
        while (**p) {
            struct jv *item = parse_jval(p, depth + 1);
            if (!item) { jv_free(v); return NULL; }
            if (v->len == v->cap) {
                v->cap = v->cap ? v->cap * 2 : 8;
                v->items = realloc(v->items, v->cap * sizeof(struct jv *));
            }
            v->items[v->len++] = item;
            skip_ws(p);
            if (**p == ',') { (*p)++; continue; }
            if (**p == ']') { (*p)++; break; }
            jv_free(v);
            return NULL;
        }
        return v;
    }
    if (!strncmp(*p, "true", 4)) { *p += 4; struct jv *v = jv_new(J_BOOL); v->bval = 1; return v; }
    if (!strncmp(*p, "false", 5)) { *p += 5; struct jv *v = jv_new(J_BOOL); v->bval = 0; return v; }
    if (!strncmp(*p, "null", 4)) { *p += 4; return jv_new(J_NULL); }
    if (c == '-' || isdigit((unsigned char)c)) {
        char *end = NULL;
        double d = strtod(*p, &end);
        if (end == *p) return NULL;
        *p = end;
        struct jv *v = jv_new(J_NUM);
        v->dval = d;
        return v;
    }
    return NULL;
}

static struct jv *json_parse(const char *s)
{
    if (!s) return NULL;
    const char *p = s;
    return parse_jval(&p, 0);
}

static struct jv *jkey(const struct jv *o, const char *k)
{
    if (!o || o->type != J_OBJ) return NULL;
    for (size_t i = 0; i < o->len; i++)
        if (!strcmp(o->keys[i], k)) return o->items[i];
    return NULL;
}

static struct jv *jidx(const struct jv *a, size_t idx)
{
    if (!a || a->type != J_ARR || idx >= a->len) return NULL;
    return a->items[idx];
}

static const char *jstr(const struct jv *v)
{
    return (v && v->type == J_STR && v->sval) ? v->sval : "";
}

static long long jnum(const struct jv *v, long long def)
{
    if (!v) return def;
    if (v->type == J_NUM) return (long long)v->dval;
    if (v->type == J_STR && v->sval && v->sval[0]) return atoll(v->sval);
    return def;
}

/* Extract visible text from InnerTube {"simpleText":...} or {"runs":[{"text":...}]}. */
static void jtext(const struct jv *v, char *dst, size_t size)
{
    if (!v) { dst[0] = 0; return; }
    if (v->type == J_STR) { clean_tsv(v->sval, dst, size); return; }
    const char *st = jstr(jkey(v, "simpleText"));
    if (st[0]) { clean_tsv(st, dst, size); return; }
    struct jv *runs = jkey(v, "runs");
    if (runs && runs->type == J_ARR) {
        struct sbuf b = { 0 };
        for (size_t i = 0; i < runs->len; i++) {
            const char *t = jstr(jkey(runs->items[i], "text"));
            if (t[0]) sb_str(&b, t);
        }
        clean_tsv(b.p ? b.p : "", dst, size);
        free(b.p);
        return;
    }
    dst[0] = 0;
}

/* Find the first nested object value for key want via bounded DFS. */
static struct jv *jfind_key(struct jv *v, const char *want, int depth)
{
    if (!v || depth > 24) return NULL;
    if (v->type == J_OBJ) {
        for (size_t i = 0; i < v->len; i++) {
            if (!strcmp(v->keys[i], want)) return v->items[i];
            struct jv *r = jfind_key(v->items[i], want, depth + 1);
            if (r) return r;
        }
    } else if (v->type == J_ARR) {
        for (size_t i = 0; i < v->len; i++) {
            struct jv *r = jfind_key(v->items[i], want, depth + 1);
            if (r) return r;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* HTTP via curl (fork + execvp, zero shell interpolation)             */
/* ------------------------------------------------------------------ */

/* Execute curl to fetch or POST url. When post_body != NULL it is sent via
 * stdin (--data-binary @-). On success returns HTTP status and fills out. */
/* 1 once any server has answered: an empty list is then really empty, and not
 * a player without a connection. */
static int online;
/* After the sentence, "offline" as a field of its own: the menu that asked then
 * leads to Wi-Fi instead of only saying it. */
#define OFFLINE "Couldn't reach YouTube. Check your Wi-Fi and try again.\toffline"

/* Why a song could not be had. One sentence for everything sends the owner
 * looking for the fault in the wrong place. Those up to WHY_SONG are answers to
 * the same question asked in several ways, in the order of how much they tell:
 * the highest one is shown. */
enum why {
    GOT_IT,
    WHY_OFFLINE,        /* no answer at all */
    WHY_BUSY,           /* YouTube wants to be left alone for a while */
    WHY_CHANGED,        /* an answer that this version cannot read */
    WHY_CHECK,          /* YouTube wants proof that a person is asking */
    WHY_SIGN_IN,        /* the same, and nobody is signed in: that is the proof it names */
    WHY_AGE,
    WHY_COUNTRY,
    WHY_SONG,           /* gone, private, or never there */
    WHY_STOPPED,        /* YouTube ended the download before its end */
    WHY_LONG,           /* more than MAX_MEDIA_BYTES */
    WHY_DAMAGED,
    WHY_SPACE,
};

/* Print the reason for the owner and return the exit status. The pages show the
 * first sentence as a heading and the rest under it, 159 bytes at most. */
static int say_why(enum why why)
{
    static const char *const text[] = {
        [GOT_IT] = "",
        [WHY_OFFLINE] = OFFLINE,
        [WHY_BUSY] = "YouTube is busy. Try again in a few minutes.",
        [WHY_CHANGED] = "YouTube answered in a way this version doesn't know. Look for an update to Iridium.",
        [WHY_CHECK] = "YouTube refused the download. It wants proof that you're not a bot. Other songs may be refused too.",
        [WHY_SIGN_IN] = "YouTube refused the download. It asks you to sign in to show you're not a bot.",
        [WHY_AGE] = "YouTube limits this song by age. Choose another one.",
        [WHY_COUNTRY] = "This song isn't available in your country. Choose another one.",
        [WHY_SONG] = "This song isn't available on YouTube. Choose another one.",
        [WHY_STOPPED] = "YouTube stopped the download partway. Nothing was added to your iPod.",
        [WHY_LONG] = "This song is too long for your iPod. Choose a shorter one.",
        [WHY_DAMAGED] = "The song was damaged on the way. Try again.",
        [WHY_SPACE] = "Your Y2 is out of space. Delete something, then try again.",
    };
    printf("error\t%s\n", text[why]);
    return 1;
}

static int pipe_cloexec(int fds[2])
{
    if (pipe(fds) < 0) return -1;
    fcntl(fds[0], F_SETFD, fcntl(fds[0], F_GETFD) | FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, fcntl(fds[1], F_GETFD) | FD_CLOEXEC);
    return 0;
}

static int http_call(const char *url, const char *post_body, const char *const *headers,
                     int max_time_s, struct sbuf *out)
{
    for (int attempt = 0; attempt < 2; attempt++) {
        int out_p[2], in_p[2];
        out->n = 0;
        if (out->p) out->p[0] = 0;
        if (pipe_cloexec(out_p) < 0) return -1;
        if (post_body && pipe_cloexec(in_p) < 0) {
            close(out_p[0]); close(out_p[1]); return -1;
        }
        pid_t pid = fork();
        if (pid < 0) {
            close(out_p[0]); close(out_p[1]);
            if (post_body) { close(in_p[0]); close(in_p[1]); }
            return -1;
        }
        if (pid == 0) {
            const char *argv[48];
            char tmax[16];
            int ac = 0;
            snprintf(tmax, sizeof(tmax), "%d", max_time_s > 0 ? max_time_s : 25);
            dup2(out_p[1], STDOUT_FILENO);
            if (post_body) dup2(in_p[0], STDIN_FILENO);
            else {
                int dn = open("/dev/null", O_RDONLY);
                if (dn >= 0) { dup2(dn, STDIN_FILENO); close(dn); }
            }
            int dn2 = open("/dev/null", O_WRONLY);
            if (dn2 >= 0) { dup2(dn2, STDERR_FILENO); close(dn2); }
            close(out_p[0]); close(out_p[1]);
            if (post_body) { close(in_p[0]); close(in_p[1]); }

            argv[ac++] = "curl";
            argv[ac++] = "-sS";
            argv[ac++] = "--compressed";
            argv[ac++] = "-L";
            argv[ac++] = "--connect-timeout";
            argv[ac++] = "10";
            argv[ac++] = "--max-time";
            argv[ac++] = tmax;
            for (int i = 0; headers && headers[i] && ac + 3 < 44; i++) {
                argv[ac++] = "-H";
                argv[ac++] = headers[i];
            }
            if (post_body) {
                argv[ac++] = "--data-binary";
                argv[ac++] = "@-";
            }
            argv[ac++] = "-w";
            argv[ac++] = "\n%{http_code}";
            argv[ac++] = url;
            argv[ac] = NULL;
            execvp("curl", (char *const *)argv);
            _exit(127);
        }
        close(out_p[1]);
        if (post_body) {
            close(in_p[0]);
            size_t blen = strlen(post_body), done = 0;
            while (done < blen) {
                ssize_t w = write(in_p[1], post_body + done, blen - done);
                if (w < 0 && errno == EINTR) continue;
                if (w <= 0) break;
                done += (size_t)w;
            }
            close(in_p[1]);
        }
        char buf[8192];
        for (;;) {
            ssize_t n = read(out_p[0], buf, sizeof(buf));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            if (out->n + (size_t)n > MAX_HTTP_BYTES) break;
            sb_put(out, buf, (size_t)n);
        }
        close(out_p[0]);
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
            ;
        if (WIFEXITED(st) && WEXITSTATUS(st) == 0 && out->n >= 4) {
            /* Strip the trailing "\nNNN" status code line written by curl -w. */
            char *nl = NULL;
            for (size_t i = out->n; i > 0; i--) {
                if (out->p[i - 1] == '\n') {
                    nl = out->p + i - 1;
                    break;
                }
            }
            int code = nl ? atoi(nl + 1) : 0;
            if (code > 0) online = 1;
            if (nl) { out->n = (size_t)(nl - out->p); out->p[out->n] = 0; }
            return code;
        }
        usleep(250000);
    }
    return 0;
}


/* Download url straight into out_path via curl; returns 0 on HTTP 2xx success. */
static int http_download_file(const char *url, const char *ua, const char *out_path, int max_time_s)
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        char tmax[16];
        snprintf(tmax, sizeof(tmax), "%d", max_time_s > 0 ? max_time_s : 180);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDOUT_FILENO);
            dup2(dn, STDERR_FILENO);
            close(dn);
        }
        execlp("curl", "curl", "-sS", "-f", "-L",
               "--connect-timeout", "10", "--max-time", tmax,
               "-A", ua ? ua : UA_IOS, "-o", out_path, url, (char *)NULL);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    struct stat sb;
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0 || stat(out_path, &sb) != 0 ||
        sb.st_size <= 0 || (size_t)sb.st_size > MAX_MEDIA_BYTES) {
        unlink(out_path);
        return -1;
    }
    return 0;
}

/* How long a download waits for a connection that dropped. The pages end one
 * that has been silent for 60 s and 90 s. */
#ifndef LOST_MS         /* a test waits less */
#define LOST_MS 45000
#endif
static const char *song_name = "Song";      /* what a download line calls it */

/* The files of a download that is not finished. A download is stopped with
 * SIGTERM (Menu, or the iPod starting): then they go too, because /tmp is
 * memory. */
static char unfinished[3][64];
static void stopped(int sig)
{
    (void)sig;
    for (int i = 0; i < 3; i++)
        if (unfinished[i][0]) unlink(unfinished[i]);
    _exit(1);
}

/* The line that the bar, speed and time left of a screen are made of. */
static void say_download(long long got, long long total)
{
    printf("@download %lld %lld %s\n", got, total > 0 ? total : 0LL, song_name);
    fflush(stdout);
}

/* Milliseconds since some moment; only the difference of two means anything. */
static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Download a media stream via bounded 1 MiB query-ranged GET requests
 * (&range=START-END) with Accept-Encoding: identity. Newly issued CDN links can
 * return transient 403 immediately after resolve, so each slice retries with
 * short exponential backoff before failing cleanly for a fresh re-resolve. A
 * connection that drops is waited for (LOST_MS), and the download goes on with
 * the slice it was at. Returns GOT_IT, or why out_path was not made. */
static enum why http_download_stream(const char *url, const char *ua, const char *out_path,
                                     long long expected_len)
{
    const long long CHUNK = 1048576LL;
    const int backoff_ms[4] = { 0, 300, 600, 1200 };
    if (expected_len > (long long)MAX_MEDIA_BYTES) return WHY_LONG;
    FILE *out = fopen(out_path, "wb");
    if (!out) return WHY_SPACE;

    /* Newly minted stream URLs can briefly answer 403 in the first ~300 ms. */
    usleep(300000);

    size_t ulen = strlen(url);
    char *rurl = malloc(ulen + 64);
    if (!rurl) { fclose(out); unlink(out_path); return WHY_SPACE; }
    const char *sep = strchr(url, '?') ? "&" : "?";

    long long off = 0;
    const char *tmp_chunk = unfinished[0];
    snprintf(unfinished[0], sizeof(unfinished[0]), "%s/yt-part-%ld", temp_dir(), (long)getpid());
    say_download(0, expected_len);

    for (int iter = 0; iter < 128; iter++) {
        if (expected_len > 0 && off >= expected_len)
            break;
        long long end = (expected_len > 0 && off + CHUNK > expected_len)
                            ? (expected_len - 1)
                            : (off + CHUNK - 1);
        long long want = end - off + 1;
        snprintf(rurl, ulen + 64, "%s%srange=%lld-%lld", url, sep, off, end);

        enum why why = WHY_OFFLINE;
        long long lost = 0;             /* when the connection went, or 0 */
        for (int refused = 0; why != GOT_IT;) {
            unlink(tmp_chunk);
            pid_t pid = fork();
            if (pid < 0) break;
            if (pid == 0) {
                int dn = open("/dev/null", O_RDWR);
                if (dn >= 0) {
                    dup2(dn, STDIN_FILENO);
                    dup2(dn, STDOUT_FILENO);
                    dup2(dn, STDERR_FILENO);
                    close(dn);
                }
                execlp("curl", "curl", "-sS", "-f", "-L",
                       "--connect-timeout", "10", "--max-time", "60",
                       "--speed-limit", "1", "--speed-time", "15",
                       "-A", ua ? ua : UA_VISION,
                       "-H", "Accept-Encoding: identity",
                       "-o", tmp_chunk, rurl, (char *)NULL);
                _exit(127);
            }
            /* A song is only a few slices: say how far this one is, or the bar
             * stands still and then jumps. */
            int st = 0;
            for (int tick = 1; waitpid(pid, &st, WNOHANG) == 0; tick++) {
                struct stat part;
                usleep(50000);
                if (tick % 5 == 0 && stat(tmp_chunk, &part) == 0)
                    say_download(off + (long long)part.st_size, expected_len);
            }
            int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
            if (code == 0) {
                why = GOT_IT;
            } else if (code == 23) {    /* curl could not write */
                why = WHY_SPACE;
                break;
            } else if (code == 22) {    /* an HTTP error: YouTube said no */
                why = WHY_STOPPED;
                if (++refused == 4) break;
                usleep((useconds_t)backoff_ms[refused] * 1000u);
            } else {
                why = WHY_OFFLINE;
                if (!lost) lost = now_ms();
                else if (now_ms() - lost >= LOST_MS) break;
                printf("@progress %d Waiting for the Connection\n",
                       expected_len > 0 ? (int)(off * 100 / expected_len) : 0);
                fflush(stdout);
                sleep(1);
            }
        }
        if (why != GOT_IT) {
            free(rurl);
            unlink(tmp_chunk);
            fclose(out);
            unlink(out_path);
            return why;
        }
        size_t got = 0;
        char *buf = read_file_all(tmp_chunk, (size_t)CHUNK + 4096u, &got);
        unlink(tmp_chunk);
        if (!buf) {
            free(rurl);
            fclose(out);
            unlink(out_path);
            return WHY_STOPPED;
        }
        if (got > 0 && fwrite(buf, 1, got, out) != got) {
            free(buf);
            free(rurl);
            fclose(out);
            unlink(out_path);
            return WHY_SPACE;
        }
        free(buf);
        off += (long long)got;
        say_download(off, expected_len);
        if ((size_t)off > MAX_MEDIA_BYTES) {
            free(rurl);
            fclose(out);
            unlink(out_path);
            return WHY_LONG;
        }
        if ((long long)got < want)
            break;
    }
    free(rurl);
    if (fclose(out) != 0) {
        unlink(out_path);
        return WHY_SPACE;
    }
    if (off <= 0 || off < expected_len) {       /* half a song is not a song */
        unlink(out_path);
        return WHY_STOPPED;
    }
    return GOT_IT;
}

/* ------------------------------------------------------------------ */
/* OAuth 2.0 TV Device-Code Sign-In + Token Persistence                */
/* ------------------------------------------------------------------ */

struct auth_state {
    char client_id[256];
    char client_secret[256];
    char access_token[1024];
    char refresh_token[512];
    long long expires_at;
    char name[128];
    char handle[128];
};

static void auth_path(char *dst, size_t sz, const char *file)
{
    snprintf(dst, sz, "%s/%s", state_dir(), file);
}

static int auth_load(struct auth_state *a)
{
    char p[512];
    memset(a, 0, sizeof(*a));
    auth_path(p, sizeof(p), "youtube-auth.json");
    char *raw = read_file_all(p, 65536, NULL);
    if (!raw) return 0;
    struct jv *root = json_parse(raw);
    free(raw);
    if (!root) return 0;
    snprintf(a->client_id, sizeof(a->client_id), "%s", jstr(jkey(root, "client_id")));
    snprintf(a->client_secret, sizeof(a->client_secret), "%s", jstr(jkey(root, "client_secret")));
    snprintf(a->access_token, sizeof(a->access_token), "%s", jstr(jkey(root, "access_token")));
    snprintf(a->refresh_token, sizeof(a->refresh_token), "%s", jstr(jkey(root, "refresh_token")));
    a->expires_at = jnum(jkey(root, "expires_at"), 0);
    snprintf(a->name, sizeof(a->name), "%s", jstr(jkey(root, "name")));
    snprintf(a->handle, sizeof(a->handle), "%s", jstr(jkey(root, "handle")));
    jv_free(root);
    return a->refresh_token[0] != 0;
}

static int auth_save(const struct auth_state *a)
{
    char p[512];
    mkdir_p(state_dir());
    auth_path(p, sizeof(p), "youtube-auth.json");
    if (!a->refresh_token[0]) {
        unlink(p);
        return 0;
    }
    struct sbuf b = { 0 };
    sb_str(&b, "{\"client_id\":"); sb_json_str(&b, a->client_id);
    sb_str(&b, ",\"client_secret\":"); sb_json_str(&b, a->client_secret);
    sb_str(&b, ",\"access_token\":"); sb_json_str(&b, a->access_token);
    sb_str(&b, ",\"refresh_token\":"); sb_json_str(&b, a->refresh_token);
    char exp[32];
    snprintf(exp, sizeof(exp), ",\"expires_at\":%lld", a->expires_at);
    sb_str(&b, exp);
    sb_str(&b, ",\"name\":"); sb_json_str(&b, a->name);
    sb_str(&b, ",\"handle\":"); sb_json_str(&b, a->handle);
    sb_str(&b, "}\n");
    int rc = write_file_atomic(p, b.p, b.n, 0600);
    free(b.p);
    return rc;
}

static char g_visitor_id[256];

/* Load or fetch YouTube's session visitorData token so /player clients that
 * enforce client consistency (such as VISIONOS) return playable streams. */
static const char *ensure_visitor_data(void)
{
    if (g_visitor_id[0]) return g_visitor_id;

    char p[512];
    auth_path(p, sizeof(p), "youtube-visitor");
    char *saved = read_file_all(p, 512, NULL);
    if (saved) {
        saved[strcspn(saved, "\r\n \t")] = 0;
        if (saved[0]) {
            snprintf(g_visitor_id, sizeof(g_visitor_id), "%s", saved);
            free(saved);
            return g_visitor_id;
        }
        free(saved);
    }

    char ua_hdr[320];
    snprintf(ua_hdr, sizeof(ua_hdr), "User-Agent: %s", UA_WEB);
    const char *hdrs[] = { "Content-Type: application/json", ua_hdr, NULL };
    const char *body = "{\"context\":{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"2.20260708.00.00\"}}}";
    struct sbuf resp = { 0 };
    int st = http_call("https://www.youtube.com/youtubei/v1/visitor_id?prettyPrint=false",
                       body, hdrs, 15, &resp);
    if (st == 200 && resp.p) {
        struct jv *root = json_parse(resp.p);
        const char *vis = jstr(jkey(jkey(root, "responseContext"), "visitorData"));
        if (vis[0]) {
            snprintf(g_visitor_id, sizeof(g_visitor_id), "%s", vis);
            mkdir_p(state_dir());
            write_file_atomic(p, vis, strlen(vis), 0644);
        }
        jv_free(root);
    }
    free(resp.p);
    return g_visitor_id;
}

/* InnerTube POST helper; injects visitorData and YouTube client headers,
 * returns parsed JSON tree (caller frees) and HTTP status. */
static struct jv *innertube_post(const char *host, const char *cname, const char *cver,
                                 int client_id, const char *ua, const char *extra_ctx,
                                 const char *bearer, const char *endpoint,
                                 const char *fields_json, int *out_status)
{
    const char *vis = ensure_visitor_data();
    char url[512], ua_hdr[320], org_hdr[160], ref_hdr[160];
    char cid_hdr[64], cver_hdr[96], vis_hdr[320], auth_hdr[1200];
    snprintf(url, sizeof(url), "https://%s/youtubei/v1/%s?prettyPrint=false", host, endpoint);
    snprintf(ua_hdr, sizeof(ua_hdr), "User-Agent: %s", ua);
    snprintf(org_hdr, sizeof(org_hdr), "Origin: https://%s", host);
    snprintf(ref_hdr, sizeof(ref_hdr), "Referer: https://%s/", host);
    snprintf(cid_hdr, sizeof(cid_hdr), "X-YouTube-Client-Name: %d", client_id);
    snprintf(cver_hdr, sizeof(cver_hdr), "X-YouTube-Client-Version: %s", cver);

    const char *hdrs[12];
    int hc = 0;
    hdrs[hc++] = "Content-Type: application/json";
    hdrs[hc++] = ua_hdr;
    hdrs[hc++] = cid_hdr;
    hdrs[hc++] = cver_hdr;
    hdrs[hc++] = org_hdr;
    hdrs[hc++] = ref_hdr;
    hdrs[hc++] = "Accept-Language: en";
    if (vis && vis[0]) {
        snprintf(vis_hdr, sizeof(vis_hdr), "X-Goog-Visitor-Id: %s", vis);
        hdrs[hc++] = vis_hdr;
    }
    if (bearer && bearer[0]) {
        snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", bearer);
        hdrs[hc++] = auth_hdr;
    }
    hdrs[hc] = NULL;

    struct sbuf body = { 0 };
    sb_str(&body, "{\"context\":{\"client\":{\"clientName\":");
    sb_json_str(&body, cname);
    sb_str(&body, ",\"clientVersion\":");
    sb_json_str(&body, cver);
    sb_str(&body, ",\"hl\":\"en\",\"gl\":\"US\"");
    if (vis && vis[0]) {
        sb_str(&body, ",\"visitorData\":");
        sb_json_str(&body, vis);
    }
    if (extra_ctx && extra_ctx[0]) { sb_ch(&body, ','); sb_str(&body, extra_ctx); }
    sb_str(&body, "},\"user\":{\"lockedSafetyMode\":false}}");
    if (fields_json && fields_json[0]) { sb_ch(&body, ','); sb_str(&body, fields_json); }
    sb_ch(&body, '}');

    struct sbuf resp = { 0 };
    int st = http_call(url, body.p, hdrs, 25, &resp);
    free(body.p);
    if (out_status) *out_status = st;
    struct jv *root = resp.n ? json_parse(resp.p) : NULL;
    free(resp.p);
    if (root && !g_visitor_id[0]) {
        const char *rv = jstr(jkey(jkey(root, "responseContext"), "visitorData"));
        if (rv[0]) {
            char p[512];
            snprintf(g_visitor_id, sizeof(g_visitor_id), "%s", rv);
            auth_path(p, sizeof(p), "youtube-visitor");
            mkdir_p(state_dir());
            write_file_atomic(p, rv, strlen(rv), 0644);
        }
    }
    return root;
}

/* Refresh TV access token if expired; returns 1 when a valid bearer is ready. */
static int ensure_tv_bearer(struct auth_state *a)
{
    if (!auth_load(a)) return 0;
    time_t now = time(NULL);
    if (a->access_token[0] && (long long)now < a->expires_at)
        return 1;
    struct sbuf body = { 0 };
    sb_str(&body, "{\"client_id\":"); sb_json_str(&body, a->client_id);
    sb_str(&body, ",\"client_secret\":"); sb_json_str(&body, a->client_secret);
    sb_str(&body, ",\"refresh_token\":"); sb_json_str(&body, a->refresh_token);
    sb_str(&body, ",\"grant_type\":\"refresh_token\"}");
    const char *hdrs[] = { "Content-Type: application/json", NULL };
    struct sbuf resp = { 0 };
    int st = http_call("https://www.youtube.com/o/oauth2/token", body.p, hdrs, 20, &resp);
    free(body.p);
    struct jv *root = resp.n ? json_parse(resp.p) : NULL;
    free(resp.p);
    if (!root) return 0;
    const char *acc = jstr(jkey(root, "access_token"));
    const char *err = jstr(jkey(root, "error"));
    if (st == 200 && acc[0]) {
        snprintf(a->access_token, sizeof(a->access_token), "%s", acc);
        a->expires_at = (long long)now + jnum(jkey(root, "expires_in"), 3600) - 60;
        auth_save(a);
        jv_free(root);
        return 1;
    }
    if (!strcmp(err, "invalid_grant")) {
        memset(a, 0, sizeof(*a));
        auth_save(a);
    }
    jv_free(root);
    return 0;
}


/* Fetch YouTube TV client_id and client_secret from the live TV web app bundle. */
static int fetch_tv_client_identity(char *id, size_t id_sz, char *sec, size_t sec_sz)
{
    char ua_hdr[160];
    snprintf(ua_hdr, sizeof(ua_hdr), "User-Agent: %s", UA_COBALT);
    const char *hdrs[] = { ua_hdr, "Referer: https://www.youtube.com/tv", "Accept-Language: en-US", NULL };
    struct sbuf page = { 0 };
    if (http_call("https://www.youtube.com/tv", NULL, hdrs, 25, &page) != 200 || !page.p) {
        free(page.p);
        return -1;
    }
    const char *at = strstr(page.p, "id=\"base-js\"");
    if (!at) at = strstr(page.p, "base-js");
    const char *src = at ? strstr(at, "src=\"") : NULL;
    if (!src) { free(page.p); return -1; }
    src += 5;
    const char *end = strchr(src, '"');
    if (!end || (size_t)(end - src) > 512) { free(page.p); return -1; }
    char js_url[600];
    if (!strncmp(src, "http", 4))
        snprintf(js_url, sizeof(js_url), "%.*s", (int)(end - src), src);
    else
        snprintf(js_url, sizeof(js_url), "https://www.youtube.com%.*s", (int)(end - src), src);
    free(page.p);

    const char *jhdrs[] = { ua_hdr, NULL };
    struct sbuf js = { 0 };
    if (http_call(js_url, NULL, jhdrs, 30, &js) != 200 || !js.p) {
        free(js.p);
        return -1;
    }
    int found = 0;
    for (const char *p = js.p; (p = strstr(p, "clientId:\"")) != NULL; p += 10) {
        const char *a = p + 10;
        const char *b = strchr(a, '"');
        if (!b || strncmp(b, "\",", 2) != 0) continue;
        const char *q = strchr(b + 2, '"');
        if (!q || q[-1] != ':') continue;
        const char *e = strchr(q + 1, '"');
        if (!e || (size_t)(b - a) >= id_sz || (size_t)(e - (q + 1)) >= sec_sz) continue;
        if (b == a || e == q + 1) continue;
        snprintf(id, id_sz, "%.*s", (int)(b - a), a);
        snprintf(sec, sec_sz, "%.*s", (int)(e - (q + 1)), q + 1);
        found = 1;
        break;
    }
    free(js.p);
    return found ? 0 : -1;
}

static int cmd_auth_state(void)
{
    struct auth_state a;
    int in = auth_load(&a);
    printf("signed_in\t%d\t%s\t%s\n", in ? 1 : 0, in ? a.name : "", in ? a.handle : "");
    return 0;
}


static int cmd_auth_begin(void)
{
    char cid[256], csec[256];
    if (fetch_tv_client_identity(cid, sizeof(cid), csec, sizeof(csec)) != 0) {
        printf("error\t" OFFLINE "\n");
        return 1;
    }
    unsigned int r1 = (unsigned int)time(NULL) ^ (unsigned int)getpid();
    unsigned int r2 = (unsigned int)clock() * 2654435761u;
    int ufd = open("/dev/urandom", O_RDONLY);
    if (ufd >= 0) {
        ssize_t n1 = read(ufd, &r1, sizeof(r1));
        ssize_t n2 = read(ufd, &r2, sizeof(r2));
        (void)n1; (void)n2;
        close(ufd);
    }
    char uuid[48];
    snprintf(uuid, sizeof(uuid), "%08x-%04x-4%03x-%04x-%08x%04x",
             r1, r2 & 0xffffu, (r1 >> 16) & 0xfffu, (r2 & 0x3fffu) | 0x8000u, r1 ^ r2, (r2 >> 16) & 0xffffu);

    struct sbuf body = { 0 };
    sb_str(&body, "{\"client_id\":"); sb_json_str(&body, cid);
    sb_str(&body, ",\"scope\":"); sb_json_str(&body, OAUTH_SCOPE);
    sb_str(&body, ",\"device_id\":"); sb_json_str(&body, uuid);
    sb_str(&body, ",\"device_model\":\"ytlr::\"}");
    const char *hdrs[] = { "Content-Type: application/json", NULL };
    struct sbuf resp = { 0 };
    int st = http_call("https://www.youtube.com/o/oauth2/device/code", body.p, hdrs, 20, &resp);
    free(body.p);
    struct jv *root = resp.n ? json_parse(resp.p) : NULL;
    free(resp.p);
    if (!root || st != 200) {
        jv_free(root);
        printf("error\tYouTube didn't give a code. Try again in a minute.\n");
        return 1;
    }
    const char *dev_code = jstr(jkey(root, "device_code"));
    const char *user_code = jstr(jkey(root, "user_code"));
    const char *vurl = jstr(jkey(root, "verification_url"));
    long long interval = jnum(jkey(root, "interval"), 5);
    long long exp_in = jnum(jkey(root, "expires_in"), 1800);
    if (!dev_code[0] || !user_code[0]) {
        jv_free(root);
        printf("error\tYouTube didn't give a code. Try again in a minute.\n");
        return 1;
    }
    if (!vurl[0]) vurl = "https://www.google.com/device";

    struct sbuf pend = { 0 };
    sb_str(&pend, "{\"client_id\":"); sb_json_str(&pend, cid);
    sb_str(&pend, ",\"client_secret\":"); sb_json_str(&pend, csec);
    sb_str(&pend, ",\"device_code\":"); sb_json_str(&pend, dev_code);
    char expbuf[64];
    snprintf(expbuf, sizeof(expbuf), ",\"expires_at\":%lld}", (long long)time(NULL) + exp_in);
    sb_str(&pend, expbuf);

    mkdir_p(state_dir());
    char pp[512];
    auth_path(pp, sizeof(pp), "youtube-pending.json");
    write_file_atomic(pp, pend.p, pend.n, 0600);
    free(pend.p);

    printf("code\t%s\t%s\t%lld\t%lld\n", user_code, vurl, interval, exp_in);
    jv_free(root);
    return 0;
}


static int cmd_auth_poll(void)
{
    char pp[512];
    auth_path(pp, sizeof(pp), "youtube-pending.json");
    char *raw = read_file_all(pp, 16384, NULL);
    struct jv *pj = raw ? json_parse(raw) : NULL;
    free(raw);
    if (!pj) {
        printf("error\tThe code ran out. Try again to get a new one.\n");
        return 1;
    }
    long long exp_at = jnum(jkey(pj, "expires_at"), 0);
    if ((long long)time(NULL) >= exp_at) {
        jv_free(pj);
        unlink(pp);
        printf("error\tThe code ran out. Try again to get a new one.\n");
        return 1;
    }
    struct sbuf body = { 0 };
    sb_str(&body, "{\"client_id\":"); sb_json_str(&body, jstr(jkey(pj, "client_id")));
    sb_str(&body, ",\"client_secret\":"); sb_json_str(&body, jstr(jkey(pj, "client_secret")));
    sb_str(&body, ",\"code\":"); sb_json_str(&body, jstr(jkey(pj, "device_code")));
    sb_str(&body, ",\"grant_type\":\"http://oauth.net/grant_type/device/1.0\"}");
    const char *hdrs[] = { "Content-Type: application/json", NULL };
    struct sbuf resp = { 0 };
    int st = http_call("https://www.youtube.com/o/oauth2/token", body.p, hdrs, 20, &resp);
    free(body.p);
    struct jv *tj = resp.n ? json_parse(resp.p) : NULL;
    free(resp.p);
    if (!tj) {
        jv_free(pj);
        printf("pending\n");
        return 0;
    }
    const char *err = jstr(jkey(tj, "error"));
    if (!strcmp(err, "authorization_pending")) {
        jv_free(tj); jv_free(pj);
        printf("pending\n");
        return 0;
    }
    if (!strcmp(err, "slow_down")) {
        jv_free(tj); jv_free(pj);
        printf("slow_down\n");
        return 0;
    }
    const char *acc = jstr(jkey(tj, "access_token"));
    const char *ref = jstr(jkey(tj, "refresh_token"));
    if (err[0] || st != 200 || !acc[0] || !ref[0]) {
        const char *msg = !strcmp(err, "access_denied")
            ? "You didn't allow the sign-in. Try again if you want to use your playlists."
            : !strcmp(err, "expired_token")
            ? "The code ran out. Try again to get a new one."
            : "The sign-in didn't work. Try again.";
        printf("error\t%s\n", msg);
        jv_free(tj); jv_free(pj);
        unlink(pp);
        return 1;
    }

    struct auth_state a;
    memset(&a, 0, sizeof(a));
    snprintf(a.client_id, sizeof(a.client_id), "%s", jstr(jkey(pj, "client_id")));
    snprintf(a.client_secret, sizeof(a.client_secret), "%s", jstr(jkey(pj, "client_secret")));
    snprintf(a.access_token, sizeof(a.access_token), "%s", acc);
    snprintf(a.refresh_token, sizeof(a.refresh_token), "%s", ref);
    a.expires_at = (long long)time(NULL) + jnum(jkey(tj, "expires_in"), 3600) - 60;
    jv_free(tj);
    jv_free(pj);
    unlink(pp);

    int ast = 0;
    struct jv *aj = innertube_post("www.youtube.com", "TVHTML5", "7.20260707.07.00",
                                   7, UA_TV, NULL, a.access_token,
                                   "account/accounts_list", NULL, &ast);
    if (aj && ast == 200) {
        struct jv *item = jfind_key(aj, "accountItem", 0);
        if (!item) item = jfind_key(aj, "accountItemRenderer", 0);
        if (item) {
            jtext(jkey(item, "accountName"), a.name, sizeof(a.name));
            jtext(jkey(item, "channelHandle"), a.handle, sizeof(a.handle));
        }
    }
    jv_free(aj);
    auth_save(&a);
    printf("ok\t%s\t%s\n", a.name[0] ? a.name : "Signed in", a.handle);
    return 0;
}


static int cmd_auth_logout(void)
{
    struct auth_state a;
    if (auth_load(&a)) {
        const char *tok = a.access_token[0] ? a.access_token : a.refresh_token;
        if (tok[0]) {
            struct sbuf u = { 0 }, resp = { 0 };
            sb_str(&u, "https://www.youtube.com/o/oauth2/revoke?token=");
            url_encode(&u, tok);
            const char *hdrs[] = { NULL };
            http_call(u.p, NULL, hdrs, 10, &resp);
            free(u.p); free(resp.p);
        }
    }
    char p[512];
    auth_path(p, sizeof(p), "youtube-auth.json");
    unlink(p);
    auth_path(p, sizeof(p), "youtube-pending.json");
    unlink(p);
    printf("ok\n");
    return 0;
}


/* ------------------------------------------------------------------ */
/* Search and playlist extraction                                      */
/* ------------------------------------------------------------------ */

struct yt_row {
    char id[40];
    char dur[24];
    char title[160];
    char artist[128];
    char album[128];
    char thumb[384];
};

/* YouTube's own channels are called "NAME - Topic": the artist is NAME. */
static void artist_only(char *artist)
{
    size_t n = strlen(artist);
    if (n > 8 && !strcmp(artist + n - 8, " - Topic")) artist[n - 8] = 0;
}

static int add_row_unique(struct yt_row *rows, int *n, int max, const struct yt_row *cand)
{
    if (!cand->id[0] || !cand->title[0] || *n >= max) return 0;
    for (int i = 0; i < *n; i++)
        if (!strcmp(rows[i].id, cand->id)) return 0;
    rows[*n] = *cand;
    artist_only(rows[(*n)++].artist);
    return 1;
}

/* Pick the largest thumbnail URL inside an InnerTube thumbnail object. */
static void extract_thumb(const struct jv *t, char *dst, size_t sz)
{
    dst[0] = 0;
    struct jv *arr = jkey(t, "thumbnails");
    if (!arr || arr->type != J_ARR || arr->len == 0) return;
    const char *u = jstr(jkey(arr->items[arr->len - 1], "url"));
    if (!strncmp(u, "//", 2)) snprintf(dst, sz, "https:%s", u);
    else snprintf(dst, sz, "%s", u);
}

/* Parse a YouTube Music responsive list item renderer into yt_row. */
static void parse_music_row(const struct jv *r, struct yt_row *out)
{
    memset(out, 0, sizeof(*out));
    const char *vid = jstr(jkey(jkey(r, "playlistItemData"), "videoId"));
    if (!vid[0]) {
        struct jv *ov = jkey(jkey(jkey(r, "overlay"), "musicItemThumbnailOverlayRenderer"), "content");
        vid = jstr(jkey(jkey(jkey(jkey(ov, "musicPlayButtonRenderer"), "playNavigationEndpoint"),
                             "watchEndpoint"), "videoId"));
    }
    if (!vid[0]) return;
    snprintf(out->id, sizeof(out->id), "%s", vid);

    struct jv *cols = jkey(r, "flexColumns");
    if (cols && cols->type == J_ARR) {
        if (cols->len >= 1) {
            struct jv *txt = jkey(jkey(cols->items[0], "musicResponsiveListItemFlexColumnRenderer"), "text");
            jtext(txt, out->title, sizeof(out->title));
        }
        if (cols->len >= 2) {
            struct jv *txt = jkey(jkey(cols->items[1], "musicResponsiveListItemFlexColumnRenderer"), "text");
            struct jv *runs = jkey(txt, "runs");
            if (runs && runs->type == J_ARR) {
                for (size_t i = 0; i < runs->len; i++) {
                    const char *s = jstr(jkey(runs->items[i], "text"));
                    if (!s[0] || !strcmp(s, " \xe2\x80\xa2 ") || !strcmp(s, " • ")) continue;
                    const char *bid = jstr(jkey(jkey(jkey(runs->items[i], "navigationEndpoint"),
                                                     "browseEndpoint"), "browseId"));
                    if (!strncmp(bid, "UC", 2) && !out->artist[0])
                        clean_tsv(s, out->artist, sizeof(out->artist));
                    else if (!strncmp(bid, "MPRE", 4) && !out->album[0])
                        clean_tsv(s, out->album, sizeof(out->album));
                    else if (strchr(s, ':') && strlen(s) <= 8 && isdigit((unsigned char)s[0]))
                        clean_tsv(s, out->dur, sizeof(out->dur));
                    else if (!out->artist[0] && !strstr(s, "views") && !strstr(s, "plays") &&
                             strcasecmp(s, "Song") != 0 && strcasecmp(s, "Video") != 0)
                        clean_tsv(s, out->artist, sizeof(out->artist));
                }
            } else {
                jtext(txt, out->artist, sizeof(out->artist));
            }
        }
    }
    extract_thumb(jkey(jkey(jkey(r, "thumbnail"), "musicThumbnailRenderer"), "thumbnail"),
                  out->thumb, sizeof(out->thumb));
    if (!out->thumb[0])
        snprintf(out->thumb, sizeof(out->thumb), "https://i.ytimg.com/vi/%s/hqdefault.jpg", out->id);
}

/* Parse standard YouTube videoRenderer / playlistVideoRenderer into yt_row. */
static void parse_video_row(const struct jv *r, struct yt_row *out)
{
    memset(out, 0, sizeof(*out));
    const char *vid = jstr(jkey(r, "videoId"));
    if (!vid[0]) return;
    snprintf(out->id, sizeof(out->id), "%s", vid);
    jtext(jkey(r, "title"), out->title, sizeof(out->title));
    jtext(jkey(r, "ownerText"), out->artist, sizeof(out->artist));
    if (!out->artist[0]) jtext(jkey(r, "shortBylineText"), out->artist, sizeof(out->artist));
    jtext(jkey(r, "lengthText"), out->dur, sizeof(out->dur));
    extract_thumb(jkey(r, "thumbnail"), out->thumb, sizeof(out->thumb));
    if (!out->thumb[0])
        snprintf(out->thumb, sizeof(out->thumb), "https://i.ytimg.com/vi/%s/hqdefault.jpg", out->id);
}

/* The code sign-in is for YouTube's TV interface, and that answers with tiles:
 * one for each video or playlist, contentType saying which. These read what
 * both kinds share: the title, the first line under it (who it is by), and the
 * text over the picture (a length, or how many videos). */
static int tile_is(const struct jv *t, const char *kind)
{
    return strstr(jstr(jkey(t, "contentType")), kind) != NULL;
}

static void tile_title(const struct jv *t, char *out, size_t size)
{
    jtext(jkey(jkey(jkey(t, "metadata"), "tileMetadataRenderer"), "title"), out, size);
}

static void tile_line(const struct jv *t, char *out, size_t size)
{
    struct jv *lines = jkey(jkey(jkey(t, "metadata"), "tileMetadataRenderer"), "lines");
    out[0] = 0;
    if (!lines || lines->type != J_ARR || !lines->len)
        return;
    struct jv *items = jkey(jkey(lines->items[0], "lineRenderer"), "items");
    for (size_t i = 0; items && items->type == J_ARR && i < items->len && !out[0]; i++)
        jtext(jkey(jkey(items->items[i], "lineItemRenderer"), "text"), out, size);
}

static void tile_overlay(const struct jv *t, char *out, size_t size)
{
    struct jv *all = jkey(jkey(jkey(t, "header"), "tileHeaderRenderer"), "thumbnailOverlays");
    out[0] = 0;
    for (size_t i = 0; all && all->type == J_ARR && i < all->len && !out[0]; i++)
        jtext(jkey(jkey(all->items[i], "thumbnailOverlayTimeStatusRenderer"), "text"), out, size);
}

static void parse_tile_row(const struct jv *t, struct yt_row *out)
{
    memset(out, 0, sizeof(*out));
    const char *id = jstr(jkey(t, "contentId"));
    if (!id[0])
        id = jstr(jkey(jkey(jkey(t, "onSelectCommand"), "watchEndpoint"), "videoId"));
    if (!id[0] || !tile_is(t, "VIDEO"))
        return;
    snprintf(out->id, sizeof(out->id), "%s", id);
    tile_title(t, out->title, sizeof(out->title));
    tile_line(t, out->artist, sizeof(out->artist));
    tile_overlay(t, out->dur, sizeof(out->dur));
    extract_thumb(jkey(jkey(jkey(t, "header"), "tileHeaderRenderer"), "thumbnail"),
                  out->thumb, sizeof(out->thumb));
    if (!out->thumb[0])
        snprintf(out->thumb, sizeof(out->thumb), "https://i.ytimg.com/vi/%s/hqdefault.jpg", out->id);
}

/* Where the next page of a list starts, or "". A long playlist comes 15 songs
 * at a time. */
static const char *next_page(struct jv *v, int depth)
{
    const char *at = "";
    if (!v || depth > 28)
        return at;
    if (v->type == J_OBJ)
        at = jstr(jkey(jkey(v, "nextContinuationData"), "continuation"));
    for (size_t i = 0; !at[0] && (v->type == J_OBJ || v->type == J_ARR) && i < v->len; i++)
        at = next_page(v->items[i], depth + 1);
    return at;
}

/* Recursively gather track rows from any InnerTube search or playlist tree. */
static void collect_tracks(struct jv *v, struct yt_row *rows, int *n, int max, int depth)
{
    if (!v || depth > 28 || *n >= max) return;
    if (v->type == J_OBJ) {
        struct jv *m = jkey(v, "musicResponsiveListItemRenderer");
        if (m) {
            struct yt_row row;
            parse_music_row(m, &row);
            add_row_unique(rows, n, max, &row);
        }
        struct jv *vr = jkey(v, "videoRenderer");
        if (!vr) vr = jkey(v, "playlistVideoRenderer");
        if (!vr) vr = jkey(v, "playlistPanelVideoRenderer");
        if (vr) {
            struct yt_row row;
            parse_video_row(vr, &row);
            add_row_unique(rows, n, max, &row);
        }
        struct jv *tile = jkey(v, "tileRenderer");
        if (tile) {
            struct yt_row row;
            parse_tile_row(tile, &row);
            add_row_unique(rows, n, max, &row);
        }
        for (size_t i = 0; i < v->len && *n < max; i++)
            collect_tracks(v->items[i], rows, n, max, depth + 1);
    } else if (v->type == J_ARR) {
        for (size_t i = 0; i < v->len && *n < max; i++)
            collect_tracks(v->items[i], rows, n, max, depth + 1);
    }
}

/* Print the songs of a list, and keep them for cmd_download(). */
static int say_rows(const struct yt_row *rows, int n, int brief)
{
    char p[512];
    struct sbuf b = { 0 };
    if (n == 0 && !online) {
        printf("error\t" OFFLINE "\n");
        return 1;
    }
    for (int i = 0; i < n; i++) {
        char line[1024];
        snprintf(line, sizeof(line), "%s\t%s\t%s\t%s\t%s", rows[i].id,
                 rows[i].dur[0] ? rows[i].dur : "--:--", rows[i].title,
                 rows[i].artist[0] ? rows[i].artist : "YouTube", rows[i].album);
        if (brief) puts(line);
        else printf("%s\t%s\n", line, rows[i].thumb);
        sb_str(&b, line); sb_str(&b, "\t"); sb_str(&b, rows[i].thumb); sb_str(&b, "\n");
    }
    printf("ok\n");
    if (n) {
        mkdir_p(state_dir());
        auth_path(p, sizeof(p), "youtube-rows.tsv");
        write_file_atomic(p, b.p, b.n, 0644);
    }
    free(b.p);
    return 0;
}

/* The album and cover of song vid from the last list, where they are empty. */
static void recall_row(const char *vid, char *album, size_t asz, char *thumb, size_t tsz)
{
    char p[512], *save = NULL;
    size_t len = strlen(vid);
    auth_path(p, sizeof(p), "youtube-rows.tsv");
    char *all = read_file_all(p, 262144, NULL);
    for (char *line = all ? strtok_r(all, "\n", &save) : NULL; line; line = strtok_r(NULL, "\n", &save)) {
        char *f[6] = { 0 };
        if (strncmp(line, vid, len) != 0 || line[len] != '\t') continue;
        for (int i = 0; line && i < 6; i++) f[i] = strsep(&line, "\t");
        if (!album[0] && f[4]) snprintf(album, asz, "%s", f[4]);
        if (!thumb[0] && f[5]) snprintf(thumb, tsz, "%s", f[5]);
        break;
    }
    free(all);
}

static int cmd_search(const char *query, int brief)
{
    while (query && *query && (unsigned char)*query <= ' ') query++;
    if (!query || !query[0]) { printf("error\tType what you want to find.\n"); return 1; }
    struct yt_row rows[25];
    int n = 0;
    struct sbuf qf = { 0 };
    sb_str(&qf, "\"query\":"); sb_json_str(&qf, query);
    sb_str(&qf, ",\"params\":\"EgWKAQIIAWoMEAMQBBAJEAoQBRAV\"");
    int st = 0;
    struct jv *doc = innertube_post("music.youtube.com", "WEB_REMIX", "1.20260707.12.00",
                                    67, UA_WEB, NULL, NULL, "search", qf.p, &st);
    free(qf.p);
    if (doc && st == 200) collect_tracks(doc, rows, &n, 25, 0);
    jv_free(doc);

    if (n == 0) {
        struct sbuf qf2 = { 0 };
        sb_str(&qf2, "\"query\":"); sb_json_str(&qf2, query);
        doc = innertube_post("www.youtube.com", "WEB", "2.20260708.00.00",
                             1, UA_WEB, NULL, NULL, "search", qf2.p, &st);
        free(qf2.p);
        if (doc && st == 200) collect_tracks(doc, rows, &n, 25, 0);
        jv_free(doc);
    }

    return say_rows(rows, n, brief);
}


struct pl_row {
    char id[96];
    char count[32];
    char title[160];
};

static void add_pl_unique(struct pl_row *pls, int *n, int max, const char *id, const char *cnt, const char *title)
{
    if (!id[0] || !title[0] || *n >= max) return;
    const char *norm = !strncmp(id, "VL", 2) ? id + 2 : id;
    for (int i = 0; i < *n; i++)
        if (!strcmp(pls[i].id, norm)) return;
    snprintf(pls[*n].id, sizeof(pls[*n].id), "%s", norm);
    clean_tsv(cnt, pls[*n].count, sizeof(pls[*n].count));
    clean_tsv(title, pls[*n].title, sizeof(pls[*n].title));
    (*n)++;
}

static void collect_playlists(struct jv *v, struct pl_row *pls, int *n, int max, int depth)
{
    if (!v || depth > 28 || *n >= max) return;
    if (v->type == J_OBJ) {
        struct jv *gr = jkey(v, "gridPlaylistRenderer");
        if (!gr) gr = jkey(v, "playlistRenderer");
        if (!gr) gr = jkey(v, "compactPlaylistRenderer");
        if (gr) {
            const char *pid = jstr(jkey(gr, "playlistId"));
            char title[160], cnt[32];
            jtext(jkey(gr, "title"), title, sizeof(title));
            jtext(jkey(gr, "videoCountShortText"), cnt, sizeof(cnt));
            if (!cnt[0]) jtext(jkey(gr, "videoCountText"), cnt, sizeof(cnt));
            add_pl_unique(pls, n, max, pid, cnt, title);
        }
        struct jv *tile = jkey(v, "tileRenderer");
        if (tile && tile_is(tile, "PLAYLIST")) {
            char title[160], cnt[32];
            tile_title(tile, title, sizeof(title));
            tile_overlay(tile, cnt, sizeof(cnt));
            add_pl_unique(pls, n, max, jstr(jkey(tile, "contentId")), cnt, title);
        }
        struct jv *mr = jkey(v, "musicTwoRowItemRenderer");
        if (mr) {
            const char *bid = jstr(jkey(jkey(jkey(mr, "navigationEndpoint"), "browseEndpoint"), "browseId"));
            if (!strncmp(bid, "VL", 2)) {
                char title[160], cnt[32];
                jtext(jkey(mr, "title"), title, sizeof(title));
                jtext(jkey(mr, "subtitle"), cnt, sizeof(cnt));
                add_pl_unique(pls, n, max, bid, cnt, title);
            }
        }
        for (size_t i = 0; i < v->len && *n < max; i++)
            collect_playlists(v->items[i], pls, n, max, depth + 1);
    } else if (v->type == J_ARR) {
        for (size_t i = 0; i < v->len && *n < max; i++)
            collect_playlists(v->items[i], pls, n, max, depth + 1);
    }
}

/* Ask the TV interface for a page of its lists: browse_id, or where the last
 * page left off. */
static struct jv *tv_browse(const char *browse_id, const char *from, const char *bearer, int *st)
{
    struct sbuf f = { 0 };
    sb_str(&f, from ? "\"continuation\":" : "\"browseId\":");
    sb_json_str(&f, from ? from : browse_id);
    struct jv *doc = innertube_post("www.youtube.com", "TVHTML5", "7.20260707.07.00",
                                    7, UA_TV, NULL, bearer, "browse", f.p, st);
    free(f.p);
    return doc;
}

/* Read browse_id's list to its end, or for at most pages pages, handing each
 * page to take. */
static void tv_list(const char *browse_id, const char *bearer, int pages,
                    void (*take)(struct jv *page, void *into), void *into)
{
    char from[2048] = "";
    for (int i = 0; i < pages && (i == 0 || from[0]); i++) {
        int st = 0;
        struct jv *doc = tv_browse(browse_id, i ? from : NULL, bearer, &st);
        from[0] = 0;
        if (doc && st == 200) {
            const char *next = next_page(doc, 0);
            if (strlen(next) < sizeof(from))
                snprintf(from, sizeof(from), "%s", next);
            take(doc, into);
        }
        jv_free(doc);
    }
}

struct pl_list { struct pl_row row[40]; int n; };
static void take_playlists(struct jv *page, void *into)
{
    struct pl_list *l = into;
    collect_playlists(page, l->row, &l->n, 40, 0);
}

static int cmd_playlists(void)
{
    struct auth_state a;
    if (!ensure_tv_bearer(&a)) {
        printf("error\t%s\n", online || !a.refresh_token[0] ? "Sign in to YouTube Music first." : OFFLINE);
        return 1;
    }
    /* The owner's playlists, YouTube Music's among them: they are the same. */
    static struct pl_list l;
    struct pl_row *pls = l.row;
    tv_list("FEplaylist_aggregation", a.access_token, 3, take_playlists, &l);
    int n = l.n;
    if (!n && !online) {
        printf("error\t" OFFLINE "\n");
        return 1;
    }
    /* Always offer Liked Music / Liked Videos shortcut when signed in. */
    add_pl_unique(pls, &n, 40, "LM", "", "Liked Music");
    add_pl_unique(pls, &n, 40, "LL", "", "Liked Videos");
    for (int i = 0; i < n; i++)
        printf("%s\t%s\t%s\n", pls[i].id, pls[i].count, pls[i].title);
    printf("ok\n");
    return 0;
}


/* A place in a playlist: given songs were handed out, and the next one is song
 * skip of the page that starts at from ("" is the first page). skip is -1 at the
 * list's end. */
struct place { int given, skip; char from[2048]; };

/* Load (save 0) or keep the place the last answer about playlist bid stopped at. */
static int list_place(const char *bid, struct place *at, int save)
{
    char p[512], line[2300], *f[4] = { 0 };
    auth_path(p, sizeof(p), "youtube-more.tsv");
    if (save) {
        int n = snprintf(line, sizeof(line), "%s\t%d\t%d\t%s\n", bid, at->given, at->skip, at->from);
        if (n >= (int)sizeof(line)) return 0;
        mkdir_p(state_dir());
        return write_file_atomic(p, line, (size_t)n, 0600) == 0;
    }
    char *all = read_file_all(p, sizeof(line), NULL), *next = all;
    for (int i = 0; next && i < 4; i++) f[i] = strsep(&next, "\t\n");
    int same = f[3] && !strcmp(f[0], bid) && atoi(f[1]) == at->given && strlen(f[3]) < sizeof(at->from);
    if (same) {
        at->skip = atoi(f[2]);
        snprintf(at->from, sizeof(at->from), "%s", f[3]);
    }
    free(all);
    return same;
}

/* The songs of playlist pid from number offset on, LIST_ROWS at most; an answer
 * without one is the end. The place it stops at is kept: the next call goes on
 * there instead of reading a long list from its start again. */
#define LIST_ROWS 50                    /* what the pages of the front ends hold */
static int cmd_playlist(const char *pid, int offset, int brief)
{
    static struct { struct yt_row row[200]; int n; } page;
    static struct yt_row rows[LIST_ROWS];
    struct place at = { offset, 0, "" };
    struct auth_state a;
    char bid[128];
    int n = 0, empty = 0;

    if (!pid || !pid[0]) { printf("error\tMissing playlist id.\n"); return 1; }
    const char *bearer = ensure_tv_bearer(&a) ? a.access_token : NULL;
    snprintf(bid, sizeof(bid), "%s%s", strncmp(pid, "VL", 2) ? "VL" : "", pid);
    if (!offset || !list_place(bid, &at, 0))
        at = (struct place){ 0, 0, "" };

    while (at.skip >= 0 && n < LIST_ROWS) {
        int st = 0;
        struct jv *doc = tv_browse(bid, at.from[0] ? at.from : NULL, bearer, &st);
        if (!doc || st != 200) {            /* not the end: the next call asks again */
            jv_free(doc);
            if (!n) return say_why(online ? WHY_BUSY : WHY_OFFLINE);
            break;
        }
        const char *next = next_page(doc, 0);
        page.n = 0;
        collect_tracks(doc, page.row, &page.n, 200, 0);
        empty = page.n ? 0 : empty + 1;
        for (; at.skip < page.n && n < LIST_ROWS; at.skip++)
            if (at.given < offset) at.given++;              /* handed out before */
            else rows[n++] = page.row[at.skip], at.given++;
        if (at.skip >= page.n) {            /* on to the next page, if there is one */
            int more = next[0] && strlen(next) < sizeof(at.from) && strcmp(next, at.from) && empty < 3;
            snprintf(at.from, sizeof(at.from), "%s", more ? next : "");
            at.skip = more ? 0 : -1;
        }
        jv_free(doc);
    }
    (void)list_place(bid, &at, 1);
    if (!n && offset) { printf("ok\n"); return 0; }
    return say_rows(rows, n, brief);
}

/* ------------------------------------------------------------------ */
/* Pure-C MP4 defragmenter + iTunes tag/artwork injector               */
/* ------------------------------------------------------------------ */

struct mp4_buf {
    uint8_t *p;
    size_t n, cap;
};

static void mb_put(struct mp4_buf *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) {
        size_t nc = (b->n + n) * 2 + 4096;
        uint8_t *np = realloc(b->p, nc);
        if (!np) exit(1);
        b->p = np; b->cap = nc;
    }
    if (n) memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void mb_u8(struct mp4_buf *b, uint8_t v) { mb_put(b, &v, 1); }
static void mb_be16(struct mp4_buf *b, uint16_t v) { uint8_t x[2] = { v >> 8, v & 0xff }; mb_put(b, x, 2); }
static void mb_be32(struct mp4_buf *b, uint32_t v) {
    uint8_t x[4] = { v >> 24, (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff };
    mb_put(b, x, 4);
}
static void mb_set32(struct mp4_buf *b, size_t at, uint32_t v) {
    b->p[at] = (uint8_t)(v >> 24); b->p[at + 1] = (uint8_t)(v >> 16);
    b->p[at + 2] = (uint8_t)(v >> 8); b->p[at + 3] = (uint8_t)v;
}
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) << 32 | rd32(p + 4); }

static size_t mb_box_start(struct mp4_buf *b, const char *fourcc)
{
    size_t at = b->n;
    mb_be32(b, 0);
    mb_put(b, fourcc, 4);
    return at;
}
static void mb_box_end(struct mp4_buf *b, size_t at) { mb_set32(b, at, (uint32_t)(b->n - at)); }

/* Find a direct child MP4 box inside [start, end); returns box start or -1. */
static long find_box(const uint8_t *d, long start, long end, const char *tag, long *out_sz, long *out_hdr)
{
    long off = start;
    while (off + 8 <= end) {
        uint64_t sz = rd32(d + off);
        long hdr = 8;
        if (sz == 1) {
            if (off + 16 > end) return -1;
            sz = rd64(d + off + 8);
            hdr = 16;
        } else if (sz == 0) {
            sz = (uint64_t)(end - off);
        }
        if (sz < (uint64_t)hdr || (uint64_t)off + sz > (uint64_t)end) return -1;
        if (!memcmp(d + off + 4, tag, 4)) {
            if (out_sz) *out_sz = (long)sz;
            if (out_hdr) *out_hdr = hdr;
            return off;
        }
        off += (long)sz;
    }
    return -1;
}

static void add_ilst_text(struct mp4_buf *b, const char *atom, const char *val)
{
    if (!val || !val[0]) return;
    size_t slen = strlen(val);
    size_t it = mb_box_start(b, atom);
    size_t dt = mb_box_start(b, "data");
    mb_be32(b, 1);                                  /* UTF-8 text type = 1 */
    mb_be32(b, 0);
    mb_put(b, val, slen);
    mb_box_end(b, dt);
    mb_box_end(b, it);
}

static void add_ilst_covr(struct mp4_buf *b, const uint8_t *img, size_t len)
{
    if (!img || len < 8) return;
    uint32_t type = (img[0] == 0x89 && img[1] == 'P') ? 14u : 13u; /* PNG=14, JPEG=13 */
    size_t it = mb_box_start(b, "covr");
    size_t dt = mb_box_start(b, "data");
    mb_be32(b, type);
    mb_be32(b, 0);
    mb_put(b, img, len);
    mb_box_end(b, dt);
    mb_box_end(b, it);
}

/* Build a complete udta box holding Apple/iTunes metadata and optional cover art. */
static void build_udta(struct mp4_buf *b, const char *title, const char *artist,
                       const char *album, const char *genre, const char *year,
                       const uint8_t *img, size_t img_len)
{
    size_t ud = mb_box_start(b, "udta");
    size_t mt = mb_box_start(b, "meta");
    mb_be32(b, 0);                                  /* meta version/flags */
    size_t hd = mb_box_start(b, "hdlr");
    mb_be32(b, 0); mb_be32(b, 0);
    mb_put(b, "mdir", 4);
    mb_put(b, "appl", 4);
    mb_be32(b, 0); mb_be32(b, 0);
    mb_u8(b, 0);
    mb_box_end(b, hd);

    size_t il = mb_box_start(b, "ilst");
    add_ilst_text(b, "\xa9nam", title);
    add_ilst_text(b, "\xa9" "ART", artist);
    add_ilst_text(b, "\xa9" "alb", album);
    add_ilst_text(b, "\xa9gen", genre);
    add_ilst_text(b, "\xa9" "day", year);
    add_ilst_covr(b, img, img_len);
    mb_box_end(b, il);
    mb_box_end(b, mt);
    mb_box_end(b, ud);
}

/* Shift every stco/co64 chunk offset inside an existing moov box by delta. */
static void shift_chunk_offsets(uint8_t *d, long start, long end, int64_t delta)
{
    long off = start;
    while (off + 8 <= end) {
        uint32_t sz = rd32(d + off);
        if (sz < 8 || off + (long)sz > end) break;
        const uint8_t *t = d + off + 4;
        if (!memcmp(t, "trak", 4) || !memcmp(t, "mdia", 4) ||
            !memcmp(t, "minf", 4) || !memcmp(t, "stbl", 4)) {
            shift_chunk_offsets(d, off + 8, off + (long)sz, delta);
        } else if (!memcmp(t, "stco", 4) && sz >= 16) {
            uint32_t n = rd32(d + off + 12);
            for (uint32_t i = 0; i < n && off + 16 + (long)(i + 1) * 4 <= off + (long)sz; i++) {
                uint8_t *p = d + off + 16 + i * 4;
                uint32_t v = (uint32_t)((int64_t)rd32(p) + delta);
                p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v & 0xff;
            }
        } else if (!memcmp(t, "co64", 4) && sz >= 16) {
            uint32_t n = rd32(d + off + 12);
            for (uint32_t i = 0; i < n && off + 16 + (long)(i + 1) * 8 <= off + (long)sz; i++) {
                uint8_t *p = d + off + 16 + i * 8;
                uint64_t v = (uint64_t)((int64_t)rd64(p) + delta);
                for (int k = 0; k < 8; k++) p[k] = (uint8_t)(v >> (56 - k * 8));
            }
        }
        off += (long)sz;
    }
}

/* Convert a fragmented (moov + moof/mdat*) or progressive MP4 audio stream in
 * raw[0..raw_len] into a clean progressive iTunes M4A at out_path with
 * embedded title/artist/album/genre/year and JPEG cover art. The sound is
 * written straight from raw. Returns GOT_IT, WHY_DAMAGED or WHY_SPACE. */
static enum why mp4_build_tagged_m4a(const uint8_t *raw, size_t raw_len, const char *out_path,
                                     const char *title, const char *artist, const char *album,
                                     const char *genre, const char *year,
                                     const uint8_t *img, size_t img_len)
{
    long len = (long)raw_len;
    long moov_sz = 0, moov_hdr = 0;
    long moov_off = find_box(raw, 0, len, "moov", &moov_sz, &moov_hdr);
    if (moov_off < 0) return WHY_DAMAGED;

    long mdat_sz = 0, mdat_hdr = 0;
    long moof_test = find_box(raw, 0, len, "moof", NULL, NULL);
    if (moof_test < 0) {
        /* Already progressive MP4: rebuild moov with our udta and shift stco if needed. */
        long mdat_off = find_box(raw, 0, len, "mdat", &mdat_sz, &mdat_hdr);
        if (mdat_off < 0) return WHY_DAMAGED;
        long old_ud_sz = 0;
        long old_ud = find_box(raw, moov_off + moov_hdr, moov_off + moov_sz, "udta", &old_ud_sz, NULL);

        struct mp4_buf new_moov = { 0 };
        size_t mo = mb_box_start(&new_moov, "moov");
        long cur = moov_off + moov_hdr;
        while (cur < moov_off + moov_sz) {
            uint32_t bsz = rd32(raw + cur);
            if (bsz < 8 || cur + (long)bsz > moov_off + moov_sz) break;
            if (cur != old_ud) mb_put(&new_moov, raw + cur, bsz);
            cur += (long)bsz;
        }
        build_udta(&new_moov, title, artist, album, genre, year, img, img_len);
        mb_box_end(&new_moov, mo);

        int64_t delta = (int64_t)new_moov.n - (int64_t)moov_sz;
        if (moov_off < mdat_off && delta != 0)
            shift_chunk_offsets(new_moov.p, 8, (long)new_moov.n, delta);

        struct iovec whole[3] = {
            { (void *)raw, (size_t)moov_off },
            { new_moov.p, new_moov.n },
            { (void *)(raw + moov_off + moov_sz), raw_len - (size_t)(moov_off + moov_sz) },
        };
        int rc = write_parts_atomic(out_path, whole, 3, 0644);
        free(new_moov.p);
        return rc == 0 ? GOT_IT : WHY_SPACE;
    }

    /* Fragmented MP4 (fMP4): extract stsd/timescale, gather all moof/mdat samples,
     * and write a single standard flat progressive .m4a (ftyp + moov + mdat). */
    long mvex_sz = 0, mvex_hdr = 0, def_dur = 1024, def_sz = 0;
    long mvex_off = find_box(raw, moov_off + moov_hdr, moov_off + moov_sz, "mvex", &mvex_sz, &mvex_hdr);
    if (mvex_off >= 0) {
        long trex_sz = 0, trex_hdr = 0;
        long trex = find_box(raw, mvex_off + mvex_hdr, mvex_off + mvex_sz, "trex", &trex_sz, &trex_hdr);
        if (trex >= 0 && trex_sz >= 24) {
            def_dur = rd32(raw + trex + 16);
            def_sz = rd32(raw + trex + 20);
        }
    }

    long trak_sz = 0, trak_hdr = 0;
    long trak_off = find_box(raw, moov_off + moov_hdr, moov_off + moov_sz, "trak", &trak_sz, &trak_hdr);
    if (trak_off < 0) return WHY_DAMAGED;
    long mdia_sz = 0, mdia_hdr = 0;
    long mdia_off = find_box(raw, trak_off + trak_hdr, trak_off + trak_sz, "mdia", &mdia_sz, &mdia_hdr);
    long mdhd_sz = 0, mdhd_hdr = 0;
    long mdhd_off = mdia_off >= 0 ? find_box(raw, mdia_off + mdia_hdr, mdia_off + mdia_sz, "mdhd", &mdhd_sz, &mdhd_hdr) : -1;
    uint32_t timescale = 44100;
    if (mdhd_off >= 0 && mdhd_sz >= 24) {
        uint8_t ver = raw[mdhd_off + 8];
        timescale = rd32(raw + mdhd_off + (ver == 1 ? 28 : 20));
        if (!timescale) timescale = 44100;
    }
    long minf_sz = 0, minf_hdr = 0;
    long minf_off = mdia_off >= 0 ? find_box(raw, mdia_off + mdia_hdr, mdia_off + mdia_sz, "minf", &minf_sz, &minf_hdr) : -1;
    long stbl_sz = 0, stbl_hdr = 0;
    long stbl_off = minf_off >= 0 ? find_box(raw, minf_off + minf_hdr, minf_off + minf_sz, "stbl", &stbl_sz, &stbl_hdr) : -1;
    long stsd_sz = 0, stsd_hdr = 0;
    long stsd_off = stbl_off >= 0 ? find_box(raw, stbl_off + stbl_hdr, stbl_off + stbl_sz, "stsd", &stsd_sz, &stsd_hdr) : -1;
    if (stsd_off < 0) return WHY_DAMAGED;

    struct sample_info { uint32_t sz, dur; };
    struct sample_info *samps = NULL;
    size_t n_samp = 0, cap_samp = 0;
    uint32_t *chunk_sizes = NULL;
    size_t n_chunks = 0, cap_chunks = 0;
    /* The new file: ftyp, moov and the head of mdat, then the sound of each fragment. */
    struct iovec *part = calloc(64, sizeof(*part));
    size_t n_part = 3, cap_part = 64, sound = 0;
    if (!part) exit(1);
    uint64_t total_dur = 0;

    long off = 0;
    while (off + 8 <= len) {
        uint32_t sz = rd32(raw + off);
        if (sz < 8 || off + (long)sz > len) break;
        if (!memcmp(raw + off + 4, "moof", 4)) {
            long traf_sz = 0, traf_hdr = 0;
            long traf = find_box(raw, off + 8, off + (long)sz, "traf", &traf_sz, &traf_hdr);
            uint32_t frag_dur = (uint32_t)def_dur, frag_sz = (uint32_t)def_sz;
            if (traf >= 0) {
                long tfhd_sz = 0, tfhd_hdr = 0;
                long tfhd = find_box(raw, traf + traf_hdr, traf + traf_sz, "tfhd", &tfhd_sz, &tfhd_hdr);
                if (tfhd >= 0 && tfhd_sz >= 16) {
                    uint32_t tf_flags = rd32(raw + tfhd + 8) & 0xffffffu;
                    long tp = tfhd + 16;
                    if (tf_flags & 0x01) tp += 8;
                    if (tf_flags & 0x02) tp += 4;
                    if ((tf_flags & 0x08) && tp + 4 <= tfhd + tfhd_sz) { frag_dur = rd32(raw + tp); tp += 4; }
                    if ((tf_flags & 0x10) && tp + 4 <= tfhd + tfhd_sz) { frag_sz = rd32(raw + tp); tp += 4; }
                }
                long next_off = off + (long)sz;
                long f_mdat_sz = 0, f_mdat_hdr = 0;
                if (next_off + 8 <= len && !memcmp(raw + next_off + 4, "mdat", 4)) {
                    f_mdat_sz = (long)rd32(raw + next_off);
                    f_mdat_hdr = 8;
                    if (f_mdat_sz == 1 && next_off + 16 <= len) {
                        f_mdat_sz = (long)rd64(raw + next_off + 8);
                        f_mdat_hdr = 16;
                    }
                }
                /* Walk every trun in traf (normally 1 per fragment). */
                long tc = traf + traf_hdr;
                while (tc + 8 <= traf + traf_sz) {
                    uint32_t tsz = rd32(raw + tc);
                    if (tsz < 8 || tc + (long)tsz > traf + traf_sz) break;
                    if (!memcmp(raw + tc + 4, "trun", 4) && tsz >= 16) {
                        uint32_t tr_flags = rd32(raw + tc + 8) & 0xffffffu;
                        uint32_t cnt = rd32(raw + tc + 12);
                        long p = tc + 16;
                        if ((tr_flags & 0x01) && p + 4 <= tc + (long)tsz) p += 4; /* data_offset */
                        if ((tr_flags & 0x04) && p + 4 <= tc + (long)tsz) p += 4; /* first_sample_flags */
                        uint32_t chunk_samples = 0;
                        for (uint32_t i = 0; i < cnt; i++) {
                            uint32_t sdur = frag_dur ? frag_dur : 1024;
                            uint32_t ssz = frag_sz;
                            if ((tr_flags & 0x100) && p + 4 <= tc + (long)tsz) { sdur = rd32(raw + p); p += 4; }
                            if ((tr_flags & 0x200) && p + 4 <= tc + (long)tsz) { ssz = rd32(raw + p); p += 4; }
                            if ((tr_flags & 0x400) && p + 4 <= tc + (long)tsz) p += 4;
                            if ((tr_flags & 0x800) && p + 4 <= tc + (long)tsz) p += 4;
                            if (n_samp == cap_samp) {
                                cap_samp = cap_samp ? cap_samp * 2 : 1024;
                                samps = realloc(samps, cap_samp * sizeof(*samps));
                            }
                            samps[n_samp++] = (struct sample_info){ ssz, sdur };
                            total_dur += sdur;
                            chunk_samples++;
                        }
                        if (chunk_samples > 0) {
                            if (n_chunks == cap_chunks) {
                                cap_chunks = cap_chunks ? cap_chunks * 2 : 128;
                                chunk_sizes = realloc(chunk_sizes, cap_chunks * sizeof(uint32_t));
                            }
                            chunk_sizes[n_chunks++] = chunk_samples;
                        }
                    }
                    tc += (long)tsz;
                }
                if (f_mdat_sz > f_mdat_hdr && next_off + f_mdat_sz <= len) {
                    if (n_part == cap_part) {
                        cap_part *= 2;
                        part = realloc(part, cap_part * sizeof(*part));
                        if (!part) exit(1);
                    }
                    part[n_part].iov_base = (void *)(raw + next_off + f_mdat_hdr);
                    part[n_part].iov_len = (size_t)(f_mdat_sz - f_mdat_hdr);
                    sound += part[n_part++].iov_len;
                }
            }
        }
        off += (long)sz;
    }
    if (n_samp == 0 || sound == 0) {
        free(samps); free(chunk_sizes); free(part);
        return WHY_DAMAGED;
    }

    /* Emit progressive ftyp + moov + mdat. */
    struct mp4_buf ftyp = { 0 };
    size_t ft = mb_box_start(&ftyp, "ftyp");
    mb_put(&ftyp, "M4A ", 4);
    mb_be32(&ftyp, 0);
    mb_put(&ftyp, "M4A ", 4);
    mb_put(&ftyp, "mp42", 4);
    mb_put(&ftyp, "isom", 4);
    mb_box_end(&ftyp, ft);

    struct mp4_buf moov = { 0 };
    size_t mv = mb_box_start(&moov, "moov");
    /* mvhd (version 0, 108 bytes total) */
    size_t mvh = mb_box_start(&moov, "mvhd");
    mb_be32(&moov, 0);                              /* version + flags */
    mb_be32(&moov, 0); mb_be32(&moov, 0);           /* create / mod times */
    mb_be32(&moov, timescale);
    mb_be32(&moov, total_dur > 0xffffffffu ? 0xffffffffu : (uint32_t)total_dur);
    mb_be32(&moov, 0x00010000u);                    /* rate 1.0 */
    mb_be16(&moov, 0x0100u); mb_be16(&moov, 0);     /* volume 1.0 */
    mb_be32(&moov, 0); mb_be32(&moov, 0);
    static const uint32_t mat[9] = { 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 };
    for (int i = 0; i < 9; i++) mb_be32(&moov, mat[i]);
    for (int i = 0; i < 6; i++) mb_be32(&moov, 0);
    mb_be32(&moov, 2);                              /* next_track_id */
    mb_box_end(&moov, mvh);

    size_t tr = mb_box_start(&moov, "trak");
    size_t tk = mb_box_start(&moov, "tkhd");
    mb_be32(&moov, 7);                              /* enabled | in_movie | in_preview */
    mb_be32(&moov, 0); mb_be32(&moov, 0);
    mb_be32(&moov, 1); mb_be32(&moov, 0);           /* track_id=1 */
    mb_be32(&moov, total_dur > 0xffffffffu ? 0xffffffffu : (uint32_t)total_dur);
    mb_be32(&moov, 0); mb_be32(&moov, 0);
    mb_be16(&moov, 0); mb_be16(&moov, 0);
    mb_be16(&moov, 0x0100u); mb_be16(&moov, 0);
    for (int i = 0; i < 9; i++) mb_be32(&moov, mat[i]);
    mb_be32(&moov, 0); mb_be32(&moov, 0);
    mb_box_end(&moov, tk);

    size_t md = mb_box_start(&moov, "mdia");
    size_t mdh = mb_box_start(&moov, "mdhd");
    mb_be32(&moov, 0);
    mb_be32(&moov, 0); mb_be32(&moov, 0);
    mb_be32(&moov, timescale);
    mb_be32(&moov, total_dur > 0xffffffffu ? 0xffffffffu : (uint32_t)total_dur);
    mb_be16(&moov, 0x55c4u); mb_be16(&moov, 0);
    mb_box_end(&moov, mdh);

    size_t hdl = mb_box_start(&moov, "hdlr");
    mb_be32(&moov, 0); mb_be32(&moov, 0);
    mb_put(&moov, "soun", 4);
    mb_be32(&moov, 0); mb_be32(&moov, 0); mb_be32(&moov, 0);
    mb_put(&moov, "SoundHandler\0", 13);
    mb_box_end(&moov, hdl);

    size_t mi = mb_box_start(&moov, "minf");
    size_t smh = mb_box_start(&moov, "smhd");
    mb_be32(&moov, 0); mb_be16(&moov, 0); mb_be16(&moov, 0);
    mb_box_end(&moov, smh);

    size_t di = mb_box_start(&moov, "dinf");
    size_t dr = mb_box_start(&moov, "dref");
    mb_be32(&moov, 0); mb_be32(&moov, 1);
    size_t ur = mb_box_start(&moov, "url ");
    mb_be32(&moov, 1);
    mb_box_end(&moov, ur);
    mb_box_end(&moov, dr);
    mb_box_end(&moov, di);

    size_t st = mb_box_start(&moov, "stbl");
    mb_put(&moov, raw + stsd_off, (size_t)stsd_sz); /* verbatim mp4a + esds */

    /* stts: run-length encode sample durations */
    size_t stts = mb_box_start(&moov, "stts");
    mb_be32(&moov, 0);
    size_t stts_cnt_at = moov.n;
    mb_be32(&moov, 0);
    uint32_t stts_entries = 0, run_cnt = 0, run_dur = 0;
    for (size_t i = 0; i < n_samp; i++) {
        if (run_cnt && samps[i].dur == run_dur) { run_cnt++; continue; }
        if (run_cnt) { mb_be32(&moov, run_cnt); mb_be32(&moov, run_dur); stts_entries++; }
        run_cnt = 1; run_dur = samps[i].dur;
    }
    if (run_cnt) { mb_be32(&moov, run_cnt); mb_be32(&moov, run_dur); stts_entries++; }
    mb_set32(&moov, stts_cnt_at, stts_entries);
    mb_box_end(&moov, stts);

    /* stsc: single entry if chunk sample counts uniform, else all runs */
    size_t stsc = mb_box_start(&moov, "stsc");
    mb_be32(&moov, 0);
    size_t stsc_cnt_at = moov.n;
    mb_be32(&moov, 0);
    uint32_t stsc_entries = 0, prev_sc = 0;
    for (size_t i = 0; i < n_chunks; i++) {
        if (i == 0 || chunk_sizes[i] != prev_sc) {
            mb_be32(&moov, (uint32_t)(i + 1));
            mb_be32(&moov, chunk_sizes[i]);
            mb_be32(&moov, 1);
            prev_sc = chunk_sizes[i];
            stsc_entries++;
        }
    }
    mb_set32(&moov, stsc_cnt_at, stsc_entries);
    mb_box_end(&moov, stsc);

    /* stsz: per-sample byte sizes */
    size_t stsz = mb_box_start(&moov, "stsz");
    mb_be32(&moov, 0);
    mb_be32(&moov, 0);
    mb_be32(&moov, (uint32_t)n_samp);
    for (size_t i = 0; i < n_samp; i++) mb_be32(&moov, samps[i].sz);
    mb_box_end(&moov, stsz);

    /* stco: placeholder zeros, patched once full moov size is known */
    size_t stco = mb_box_start(&moov, "stco");
    mb_be32(&moov, 0);
    mb_be32(&moov, (uint32_t)n_chunks);
    size_t stco_table_at = moov.n;
    for (size_t i = 0; i < n_chunks; i++) mb_be32(&moov, 0);
    mb_box_end(&moov, stco);

    mb_box_end(&moov, st);
    mb_box_end(&moov, mi);
    mb_box_end(&moov, md);
    mb_box_end(&moov, tr);

    build_udta(&moov, title, artist, album, genre, year, img, img_len);
    mb_box_end(&moov, mv);

    /* Now patch stco offsets: ftyp + moov + 8-byte mdat header + chunk offset. */
    uint64_t mdat_payload_base = (uint64_t)ftyp.n + (uint64_t)moov.n + 8u;
    uint64_t pos = 0;
    size_t si = 0;
    for (size_t ci = 0; ci < n_chunks; ci++) {
        mb_set32(&moov, stco_table_at + ci * 4, (uint32_t)(mdat_payload_base + pos));
        for (uint32_t j = 0; j < chunk_sizes[ci] && si < n_samp; j++, si++)
            pos += samps[si].sz;
    }

    struct mp4_buf head = { 0 };
    mb_be32(&head, (uint32_t)(8 + sound));
    mb_put(&head, "mdat", 4);
    part[0] = (struct iovec){ ftyp.p, ftyp.n };
    part[1] = (struct iovec){ moov.p, moov.n };
    part[2] = (struct iovec){ head.p, head.n };
    int rc = write_parts_atomic(out_path, part, n_part, 0644);

    free(ftyp.p); free(moov.p); free(head.p); free(part);
    free(samps); free(chunk_sizes);
    return rc == 0 ? GOT_IT : WHY_SPACE;
}

/* ------------------------------------------------------------------ */
/* Metadata enrichment & download                                      */
/* ------------------------------------------------------------------ */

/* The letter that stands for a character in a file name, or 0 for none. */
static char plain_letter(unsigned u)
{
    /* U+00C0 to U+017F, each without its accent */
    static const char latin[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo-ouuuuyty"
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLl"
        "NnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    if (u < 0x20 || (u < 0x80 && strchr("/\\:*?\"<>|", (int)u))) return '_';
    if (u < 0x80) return (char)u;
    if (u >= 0xC0 && u <= 0x17F) return latin[u - 0xC0];
    if (u == 0x2013 || u == 0x2014) return '-';
    if (u == 0x2018 || u == 0x2019) return '\'';
    return 0;
}

/* The next character of an UTF-8 text. */
static unsigned next_char(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned u = *p++;
    if (u >= 0xC0) {            /* the first byte says how many follow */
        u &= u >= 0xF0 ? 0x07 : u >= 0xE0 ? 0x0F : 0x1F;
        while ((*p & 0xC0) == 0x80) u = u << 6 | (*p++ & 0x3F);
    }
    *s = (const char *)p;
    return u;
}

/* A text's letters and digits, small and without accents: "Dog Blood & Skrillex"
 * and "Dog Blood, Skrillex" are the same. */
static void bare(const char *s, char *out, size_t size)
{
    size_t n = 0;
    while (*s && n + 1 < size) {
        char c = plain_letter(next_char(&s));
        if (isalnum((unsigned char)c)) out[n++] = (char)tolower((unsigned char)c);
    }
    out[n] = 0;
}

/* Whether a shop's song is this one. YouTube's title may hold the artist, and
 * either title may be the longer one ("(Official Video)", "(feat. ...)"). */
static int same_song(const char *artist, const char *title, const char *shop_artist, const char *shop_title)
{
    char a[160], t[200], sa[160], st[200];
    bare(artist, a, sizeof(a)); bare(title, t, sizeof(t));
    bare(shop_artist, sa, sizeof(sa)); bare(shop_title, st, sizeof(st));
    if (strlen(sa) < 2 || strlen(st) < 2 || strlen(t) < 2) return 0;
    return (strstr(t, st) || strstr(st, t)) &&
           (strstr(a, sa) || (strlen(a) > 1 && strstr(sa, a)) || strstr(t, sa));
}

/* The address of the album's own picture when YouTube names one: those are
 * square. Anything else is a still of the video. */
static int album_picture(const char *thumb, char *url, size_t size)
{
    int w, h;
    const char *at = strstr(thumb, "googleusercontent.com/") ? strstr(thumb, "=w") : NULL;
    if (!at || sscanf(at, "=w%d-h%d", &w, &h) != 2 || w != h) return 0;
    return snprintf(url, size, "%.*s=w544-h544-l90-rj", (int)(at - thumb), thumb) < (int)size;
}

/* Ask the iTunes shop (a few seconds at most) for the song's album, genre, year
 * and cover, where they are missing. An answer that is another song's is
 * ignored: no cover is better than a wrong one. */
static void enrich_itunes_metadata(const char *artist, const char *title,
                                   char *album, size_t album_sz,
                                   char *genre, size_t genre_sz,
                                   char *year, size_t year_sz,
                                   char *art_url, size_t art_sz)
{
    struct sbuf term = { 0 }, u = { 0 }, resp = { 0 };
    if (artist && artist[0] && strcmp(artist, "YouTube") != 0) {
        sb_str(&term, artist);
        sb_ch(&term, ' ');
    }
    sb_str(&term, title);
    sb_str(&u, "https://itunes.apple.com/search?media=music&entity=song&limit=5&term=");
    url_encode(&u, term.p);
    free(term.p);

    const char *hdrs[] = { NULL };
    int st = http_call(u.p, NULL, hdrs, 4, &resp);
    free(u.p);
    struct jv *root = (st == 200 && resp.n) ? json_parse(resp.p) : NULL;
    free(resp.p);
    if (!root) return;
    struct jv *all = jkey(root, "results"), *r = NULL;
    for (int i = 0; i < 5 && (r = jidx(all, (size_t)i)) != NULL; i++)
        if (same_song(artist ? artist : "", title, jstr(jkey(r, "artistName")), jstr(jkey(r, "trackName")))) break;
        else r = NULL;
    if (r) {
        if (!album[0]) {
            const char *al = jstr(jkey(r, "collectionName"));
            if (al[0]) clean_tsv(al, album, album_sz);
        }
        if (!genre[0]) {
            const char *ge = jstr(jkey(r, "primaryGenreName"));
            if (ge[0]) clean_tsv(ge, genre, genre_sz);
        }
        if (!year[0]) {
            const char *rd = jstr(jkey(r, "releaseDate"));
            if (strlen(rd) >= 4 && isdigit((unsigned char)rd[0]))
                snprintf(year, year_sz, "%.4s", rd);
        }
        const char *au = jstr(jkey(r, "artworkUrl100"));
        if (au[0]) {
            const char *rep = strstr(au, "100x100");
            if (rep)
                snprintf(art_url, art_sz, "%.*s600x600%s", (int)(rep - au), au, rep + 7);
            else
                snprintf(art_url, art_sz, "%s", au);
        }
    }
    jv_free(root);
}

/* Host deliveries survive runner exit. Job-owned folders instead belong to
 * the guest until it finishes reading or cancels the job. */
static int new_delivery(char *dir, size_t size)
{
    char root[512];
    if (snprintf(root, sizeof root, "%s/ytmusic", state_dir()) >= (int)sizeof root ||
        snprintf(dir, size, "%s/song.XXXXXX", root) >= (int)size) return -1;
    mkdir_p(root);
    return mkdtemp(dir) ? 0 : -1;
}

/* Publish a complete three-line request without waiting for the network.
 * The library watcher passes each line as data, never as shell code. */
static int cmd_queue(const char *vid, const char *title, const char *artist)
{
    char dir[512], path[544], t[160], a[128], req[384];
    clean_tsv(title ? title : "", t, sizeof t);
    clean_tsv(artist ? artist : "", a, sizeof a);
    int n = snprintf(req, sizeof req, "%s\n%s\n%s\n", vid, t, a);
    if (n <= 0 || n >= (int)sizeof req || new_delivery(dir, sizeof dir) != 0)
        return say_why(WHY_SPACE);
    snprintf(path, sizeof path, "%s/request", dir);
    if (write_file_atomic(path, req, (size_t)n, 0600) != 0) {
        rmdir(dir);
        return say_why(WHY_SPACE);
    }
    puts("ok\tqueued");
    return 0;
}

/* The file name for a song, in plain ASCII: the iPod's own file functions, FAT
 * and HFS+ each spell other letters their own way. Accents go. A name that
 * lost whole letters gets the song's id, so that two such songs stay two
 * files. The title the iPod shows is in the song's tags. */
static void safe_filename(const char *artist, const char *title, const char *vid,
                          char *dst, size_t sz)
{
    char raw[300];
    int lost = 0;
    size_t o = 0, most = sz - 24 < 120 ? sz - 24 : 120;     /* " [id].m4a" fits after it */
    if (artist && artist[0] && strcmp(artist, "YouTube") != 0)
        snprintf(raw, sizeof(raw), "%s - %s", artist, title);
    else
        snprintf(raw, sizeof(raw), "%s", title);
    for (const char *p = raw; *p && o < most;) {
        char c = plain_letter(next_char(&p));
        if (c) dst[o++] = c;
        else lost = 1;
    }
    while (o && strchr(lost ? " .-" : " .", dst[o - 1])) o--;
    dst[o] = 0;
    /* The iPod doesn't open a file whose name begins with a space. */
    size_t junk = strspn(dst, " .-");
    memmove(dst, dst + junk, o - junk + 1);
    o -= junk;
    if (lost || !o) snprintf(dst + o, sz - o, "%s[%s]", o ? " " : "", vid);
    strcat(dst, ".m4a");
}

/* What YouTube says about a song: GOT_IT when it may be played, else why not.
 * status is the HTTP status, 0 for no answer. The reasons are English because
 * the request asks for that (hl). */
static enum why player_verdict(const struct jv *doc, int status)
{
    const struct jv *ps = jkey(doc, "playabilityStatus");
    const char *st = jstr(jkey(ps, "status")), *reason = jstr(jkey(ps, "reason"));

    if (!status) return WHY_OFFLINE;
    if (status == 429 || status >= 500) return WHY_BUSY;
    if (status != 200 || !st[0] || strstr(reason, "this app")) return WHY_CHANGED;
    if (!strcmp(st, "OK")) return GOT_IT;
    if (strstr(reason, "not a bot")) return WHY_CHECK;
    if (strstr(reason, "your age") || !strncmp(st, "AGE_", 4)) return WHY_AGE;
    if (strstr(reason, "country")) return WHY_COUNTRY;
    return WHY_SONG;
}

/* Find the address of song vid's sound, the browser name to fetch it with and
 * its length in bytes. Returns GOT_IT, or why there is none. What YouTube
 * answered goes to stderr for the log, without the song. */
static enum why resolve_audio_stream(const char *vid, char *url_out, size_t url_sz,
                                     char *ua_out, size_t ua_sz, long long *len_out)
{
    enum why why = WHY_OFFLINE;
    struct auth_state a;
    int has_auth = ensure_tv_bearer(&a);

    struct player_ctx {
        const char *name, *ver, *ua, *extra;
        int id, use_auth;
    } ctxs[] = {
        { "TVHTML5", "7.20260707.07.00", UA_TV, NULL, 7, 1 },
        { "VISIONOS", "1.02", UA_VISION, "\"deviceMake\":\"Apple\",\"deviceModel\":\"RealityDevice17,1\",\"osName\":\"visionOS\",\"osVersion\":\"26.5.23O471\"", 101, 0 },
        { "IOS", "20.10.4", UA_IOS, "\"deviceMake\":\"Apple\",\"deviceModel\":\"iPhone16,2\",\"osName\":\"iPhone\",\"osVersion\":\"18.3.2.22D82\"", 5, 0 },
        { "ANDROID_VR", "1.60.19", UA_VR, "\"deviceMake\":\"Oculus\",\"deviceModel\":\"Quest 3\",\"androidSdkVersion\":32,\"osName\":\"Android\",\"osVersion\":\"12L\"", 28, 0 },
    };

    struct sbuf fields = { 0 };
    sb_str(&fields, "\"videoId\":"); sb_json_str(&fields, vid);
    sb_str(&fields, ",\"contentCheckOk\":true,\"racyCheckOk\":true");

    for (size_t c = 0; c < sizeof(ctxs) / sizeof(ctxs[0]); c++) {
        if (ctxs[c].use_auth && !has_auth) continue;
        int st = 0;
        struct jv *doc = innertube_post("www.youtube.com", ctxs[c].name, ctxs[c].ver,
                                        ctxs[c].id, ctxs[c].ua, ctxs[c].extra,
                                        ctxs[c].use_auth ? a.access_token : NULL,
                                        "player", fields.p, &st);
        enum why verdict = player_verdict(doc, st);
        if (verdict != GOT_IT) {
            const struct jv *ps = jkey(doc, "playabilityStatus");
            fprintf(stderr, "iridium-youtube-ctl: %s: HTTP %d %s %s\n", ctxs[c].name, st,
                    jstr(jkey(ps, "status")), jstr(jkey(ps, "reason")));
            if (verdict > why) why = verdict;
            jv_free(doc);
            if (verdict == WHY_OFFLINE) break;  /* asking on would only take longer */
            continue;
        }

        struct jv *sd = jkey(doc, "streamingData");
        const char *lists[2] = { "adaptiveFormats", "formats" };
        const char *best_url = NULL;
        long long best_br = -1, best_len = -1;
        int best_rank = -99;

        for (int li = 0; li < 2; li++) {
            struct jv *arr = jkey(sd, lists[li]);
            if (!arr || arr->type != J_ARR) continue;
            for (size_t i = 0; i < arr->len; i++) {
                struct jv *f = arr->items[i];
                const char *mime = jstr(jkey(f, "mimeType"));
                const char *u = jstr(jkey(f, "url"));
                if (!u[0] || strncmp(mime, "audio/mp4", 9) != 0) continue;
                int itag = (int)jnum(jkey(f, "itag"), 0);
                long long br = jnum(jkey(f, "bitrate"), 0);
                long long cl = jnum(jkey(f, "contentLength"), -1);
                int rank = (itag == 140) ? 4 : (itag == 139) ? 2 : 1;
                if (strstr(u, "acont%3Doriginal")) rank += 2;
                if (strstr(u, "drc%3D1")) rank -= 1;
                if (rank > best_rank || (rank == best_rank && br > best_br)) {
                    best_rank = rank;
                    best_br = br;
                    best_len = cl;
                    best_url = u;
                }
            }
        }
        if (best_url && strlen(best_url) < url_sz) {
            snprintf(url_out, url_sz, "%s", best_url);
            snprintf(ua_out, ua_sz, "%s", ctxs[c].ua);
            if (len_out) *len_out = best_len;
            jv_free(doc);
            free(fields.p);
            return GOT_IT;
        }
        fprintf(stderr, "iridium-youtube-ctl: %s: playable, but no address for the sound\n", ctxs[c].name);
        if (WHY_CHANGED > why) why = WHY_CHANGED;
        jv_free(doc);
    }
    free(fields.p);
    return why == WHY_CHECK && !a.refresh_token[0] ? WHY_SIGN_IN : why;
}

static int cmd_download(const char *vid, const char *in_title, const char *in_artist,
                        const char *in_album, const char *in_thumb)
{
    char title[160], artist[128], album[128], genre[64] = "", year[16] = "", thumb[384], art_url[384] = "";
    clean_tsv(in_title && in_title[0] ? in_title : vid, title, sizeof(title));
    clean_tsv(in_artist ? in_artist : "", artist, sizeof(artist));
    artist_only(artist);
    clean_tsv(in_album ? in_album : "", album, sizeof(album));
    snprintf(thumb, sizeof(thumb), "%s", in_thumb ? in_thumb : "");
    recall_row(vid, album, sizeof(album), thumb, sizeof(thumb));
    if (!thumb[0]) snprintf(thumb, sizeof(thumb), "https://i.ytimg.com/vi/%s/hq720.jpg", vid);

    song_name = title;
    char stream_url[8192], stream_ua[320];
    long long content_len = -1;
    enum why why = resolve_audio_stream(vid, stream_url, sizeof(stream_url),
                                        stream_ua, sizeof(stream_ua), &content_len);
    if (why != GOT_IT)
        return say_why(why);

    const char *tmp_audio = unfinished[1], *tmp_img = unfinished[2];
    snprintf(unfinished[1], sizeof(unfinished[1]), "%s/yt-aud-%ld.m4a", temp_dir(), (long)getpid());
    snprintf(unfinished[2], sizeof(unfinished[2]), "%s/yt-img-%ld.jpg", temp_dir(), (long)getpid());
    signal(SIGTERM, stopped);
    why = http_download_stream(stream_url, stream_ua, tmp_audio, content_len);
    if (why == WHY_STOPPED) {           /* an address runs out: ask for a new one, once */
        why = resolve_audio_stream(vid, stream_url, sizeof(stream_url),
                                   stream_ua, sizeof(stream_ua), &content_len);
        if (why == GOT_IT)
            why = http_download_stream(stream_url, stream_ua, tmp_audio, content_len);
    }
    if (why != GOT_IT)
        return say_why(why);

    printf("@progress 100 Getting the Cover\n");
    fflush(stdout);
    enrich_itunes_metadata(artist, title, album, sizeof(album), genre, sizeof(genre),
                           year, sizeof(year), art_url, sizeof(art_url));

    /* The best picture first; the last one is there for every video. */
    char own[400] = "", still[96];
    snprintf(still, sizeof(still), "https://i.ytimg.com/vi/%s/hqdefault.jpg", vid);
    (void)album_picture(thumb, own, sizeof(own));
    const char *const cover[] = { own, art_url, thumb, still };
    int have_img = 0;
    for (int i = 0; i < 4 && !have_img; i++)
        have_img = cover[i][0] && http_download_file(cover[i], UA_WEB, tmp_img, 15) == 0;

    size_t raw_len = 0, img_len = 0;
    const uint8_t *raw = map_file(tmp_audio, &raw_len);
    uint8_t *img = have_img ? (uint8_t *)read_file_all(tmp_img, 8u * 1024u * 1024u, &img_len) : NULL;
    unlink(tmp_audio);
    unlink(tmp_img);
    if (!raw) {
        free(img);
        return say_why(WHY_DAMAGED);
    }

    printf("@progress 100 Adding to Your iPod\n");
    fflush(stdout);
    char fname[160], dest[900], dir[512];
    const char *out = getenv("IRIDIUM_YT_OUTDIR");
    if (out && *out) {
        mkdir_p(out);
    } else {
        out = NULL;
        if (new_delivery(dir, sizeof dir) != 0) why = WHY_SPACE;
    }
    safe_filename(artist, title, vid, fname, sizeof(fname));
    if (why == GOT_IT) {
        if (snprintf(dest, sizeof dest, "%s/%s", out ? out : dir, fname) >= (int)sizeof dest)
            why = WHY_SPACE;
        else
            why = mp4_build_tagged_m4a(raw, raw_len, dest, title, artist, album, genre, year, img, img_len);
        if (!out && why != GOT_IT) rmdir(dir);
    }
    munmap((void *)raw, raw_len);
    free(img);
    if (why != GOT_IT)
        return say_why(why);

    if (!out) {
        char mount[512] = "";
        const char *lib_bin = getenv("IRIDIUM_YT_LIB");
        if (!lib_bin || !*lib_bin) lib_bin = getenv("VPOD_LIBRARY_CTL");
        if (!lib_bin || !*lib_bin) lib_bin = LIBRARY_TOOL;
        char cmd[512];
        snprintf(cmd, sizeof cmd, "%s deliver", lib_bin);
        FILE *lib = popen(cmd, "r");
        if (lib) {
            if (!fgets(mount, sizeof mount, lib)) mount[0] = 0;
            if (pclose(lib) != 0) mount[0] = 0;
        }
        mount[strcspn(mount, "\r\n")] = 0;
        if (!mount[0] || access(dest, F_OK) == 0 || errno != ENOENT) {
            puts("error\tSong saved on your Y2. It will be added when your iPod library is writable.");
            return 1;
        }
        snprintf(dest, sizeof dest, "%s/Music/YTMusic/%s", mount, fname);
    }
    printf("ok\t%s\n", dest);
    return 0;
}


int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <auth-state|auth-begin|auth-poll|auth-logout|search|playlists|playlist|download|queue> ...\n", argv[0]);
        return 2;
    }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "auth-state")) {
        if (argc > 2 && !strcmp(argv[2], "keep")) {
            if (argc > 3) {
                if (strcmp(argv[3], "0") && strcmp(argv[3], "1")) {
                    puts("error\tExpected 0 or 1.");
                    return 1;
                }
                if (set_keep_originals(!strcmp(argv[3], "1")) != 0) {
                    puts("error\tCould not save the setting.");
                    return 1;
                }
                printf("ok\t%d\n", keep_originals());
                return 0;
            }
            printf("keep\t%d\n", keep_originals());
            return 0;
        }
        return cmd_auth_state();
    }
    if (!strcmp(cmd, "auth-begin")) return cmd_auth_begin();
    if (!strcmp(cmd, "auth-poll")) return cmd_auth_poll();
    if (!strcmp(cmd, "auth-logout")) return cmd_auth_logout();
    if (!strcmp(cmd, "search")) return cmd_search(argc > 2 ? argv[2] : "", argc > 3 && !strcmp(argv[3], "brief"));
    if (!strcmp(cmd, "playlists")) return cmd_playlists();
    if (!strcmp(cmd, "playlist")) {     /* ID [brief] [OFFSET] */
        int brief = argc > 3 && !strcmp(argv[3], "brief");
        return cmd_playlist(argc > 2 ? argv[2] : "", argc > 3 + brief ? atoi(argv[3 + brief]) : 0, brief);
    }
    if (!strcmp(cmd, "download") || !strcmp(cmd, "queue")) {
        if (argc < 3 || !*argv[2] || strlen(argv[2]) > 64 ||
            strspn(argv[2], "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(argv[2])) {
            puts("error\tInvalid video id.");
            return 1;
        }
        if (!strcmp(cmd, "queue"))
            return cmd_queue(argv[2], argc > 3 ? argv[3] : NULL, argc > 4 ? argv[4] : NULL);
    }
    if (!strcmp(cmd, "download"))
        return cmd_download(argc > 2 ? argv[2] : "", argc > 3 ? argv[3] : "",
                            argc > 4 ? argv[4] : "", argc > 5 ? argv[5] : "",
                            argc > 6 ? argv[6] : "");
    fprintf(stderr, "iridium-youtube-ctl: unknown verb %s\n", cmd);
    return 2;
}
