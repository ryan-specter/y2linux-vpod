/*
 * podium-ytauth - YouTube OAuth 2.0 Device Authorization client for Y2Linux.
 *
 * Implements Google's OAuth 2.0 device flow (https://oauth2.googleapis.com)
 * and YouTube Data API v3 playlist/item listing over TLS (OpenSSL / LibreSSL),
 * using the owner's registered "TVs and Limited Input devices" client JSON.
 *
 * Commands:
 *   podium-ytauth login     Request a user code, write /run/podium/youtube-login.json,
 *                           poll until authorized, and save /data/podium/youtube-token.json
 *   podium-ytauth logout    Delete stored OAuth token and login state files
 *   podium-ytauth status    Report OAuth client config and sign-in status
 *   podium-ytauth playlists Refresh token if needed and emit TSV: id<TAB>count<TAB>title
 *   podium-ytauth items ID  List video IDs in playlist ID (one per line)
 *
 * Environment overrides:
 *   PODIUM_YTAUTH_OAUTH     Path to OAuth client JSON (default /data/podium/youtube-oauth.json)
 *   PODIUM_YTAUTH_TOKEN     Path to stored token JSON (default /data/podium/youtube-token.json)
 *   PODIUM_YTAUTH_LOGIN     Path to active login status JSON (default /run/podium/youtube-login.json)
 *   PODIUM_YTAUTH_CAFILE    Optional PEM bundle override for TLS verification
 *   PODIUM_YTAUTH_FIXTURES  Directory of canned HTTP responses for offline unit tests
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <limits.h>

#define OAUTH_HOST          "oauth2.googleapis.com"
#define OAUTH_DEVICE_PATH   "/device/code"
#define OAUTH_TOKEN_PATH    "/token"
#define OAUTH_SCOPE         "https://www.googleapis.com/auth/youtube.readonly"
#define YT_API_HOST         "www.googleapis.com"

#define DEFAULT_OAUTH_PATH  "/data/podium/youtube-oauth.json"
#define DEFAULT_TOKEN_PATH  "/data/podium/youtube-token.json"
#define DEFAULT_LOGIN_PATH  "/run/podium/youtube-login.json"

/* Growable NUL-terminated heap buffer for HTTP requests, responses, and JSON. */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} sb_t;

/* Parsed OAuth client credentials from youtube-oauth.json or environment. */
typedef struct {
    char client_id[512];
    char client_secret[512];
} oauth_client_t;

/* Stored OAuth token set persisted with mode 0600. */
typedef struct {
    char   access_token[2048];
    char   refresh_token[2048];
    long   expires_at;
} oauth_token_t;

static void sb_init(sb_t *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void sb_free(sb_t *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static int sb_append_n(sb_t *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 1024;
        while (ncap < b->len + n + 1) ncap *= 2;
        char *p = realloc(b->data, ncap);
        if (!p) return -1;
        b->data = p;
        b->cap = ncap;
    }
    if (n > 0) memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int sb_append_cstr(sb_t *b, const char *s) {
    return sb_append_n(b, s, strlen(s));
}

static int sb_appendf(sb_t *b, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need < 0) {
        va_end(ap2);
        return -1;
    }
    if (b->len + (size_t)need + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 1024;
        while (ncap < b->len + (size_t)need + 1) ncap *= 2;
        char *p = realloc(b->data, ncap);
        if (!p) {
            va_end(ap2);
            return -1;
        }
        b->data = p;
        b->cap = ncap;
    }
    vsnprintf(b->data + b->len, (size_t)need + 1, fmt, ap2);
    va_end(ap2);
    b->len += (size_t)need;
    return 0;
}

static const char *cfg_path(const char *env_name, const char *fallback) {
    const char *v = getenv(env_name);
    return (v && *v) ? v : fallback;
}

/* Create parent directories for path (best-effort mkdir -p). */
static void ensure_parent_dir(const char *path, mode_t mode) {
    char buf[PATH_MAX];
    snprintf(buf, sizeof(buf), "%s", path);
    char *slash = strrchr(buf, '/');
    if (!slash || slash == buf) return;
    *slash = '\0';
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            (void)mkdir(buf, mode);
            *p = '/';
        }
    }
    (void)mkdir(buf, mode);
}

/* Read entire regular file into a NUL-terminated heap string; NULL on error. */
static char *read_file_str(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    sb_t b;
    sb_init(&b);
    char tmp[4096];
    size_t n;
    while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0) {
        if (sb_append_n(&b, tmp, n) != 0) {
            fclose(f);
            sb_free(&b);
            return NULL;
        }
    }
    fclose(f);
    if (!b.data) {
        b.data = strdup("");
        b.len = 0;
    }
    if (out_len) *out_len = b.len;
    return b.data;
}

/* Write content atomically via temp file with exact file mode. */
static int write_file_atomic(const char *path, const char *data, size_t len, mode_t mode) {
    ensure_parent_dir(path, 0755);
    char tmp[PATH_MAX + 16];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, data + done, len - done);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            close(fd);
            (void)unlink(tmp);
            return -1;
        }
        done += (size_t)w;
    }
    (void)fchmod(fd, mode);
    close(fd);
    if (rename(tmp, path) != 0) {
        (void)unlink(tmp);
        return -1;
    }
    return 0;
}

/* Append RFC 3986 percent-encoded src string into dst. */
static void sb_append_urlencode(sb_t *dst, const char *src) {
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
        unsigned char c = *p;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            sb_append_n(dst, (const char *)&c, 1);
        } else {
            char esc[3] = { '%', hex[c >> 4], hex[c & 0x0F] };
            sb_append_n(dst, esc, 3);
        }
    }
}

/* Append JSON-escaped string (without surrounding quotes) into dst. */
static void sb_append_json_str(sb_t *dst, const char *src) {
    for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            char esc[2] = { '\\', (char)c };
            sb_append_n(dst, esc, 2);
        } else if (c == '\n') {
            sb_append_n(dst, "\\n", 2);
        } else if (c == '\r') {
            sb_append_n(dst, "\\r", 2);
        } else if (c == '\t') {
            sb_append_n(dst, "\\t", 2);
        } else if (c < 0x20) {
            sb_appendf(dst, "\\u%04x", c);
        } else {
            sb_append_n(dst, (const char *)&c, 1);
        }
    }
}

/* Encode Unicode codepoint cp as UTF-8 into sb. */
static void sb_append_utf8(sb_t *b, unsigned cp) {
    char out[4];
    if (cp <= 0x7FU) {
        out[0] = (char)cp;
        sb_append_n(b, out, 1);
    } else if (cp <= 0x7FFU) {
        out[0] = (char)(0xC0U | (cp >> 6));
        out[1] = (char)(0x80U | (cp & 0x3FU));
        sb_append_n(b, out, 2);
    } else if (cp <= 0xFFFFU) {
        out[0] = (char)(0xE0U | (cp >> 12));
        out[1] = (char)(0x80U | ((cp >> 6) & 0x3FU));
        out[2] = (char)(0x80U | (cp & 0x3FU));
        sb_append_n(b, out, 3);
    } else {
        out[0] = (char)(0xF0U | (cp >> 18));
        out[1] = (char)(0x80U | ((cp >> 12) & 0x3FU));
        out[2] = (char)(0x80U | ((cp >> 6) & 0x3FU));
        out[3] = (char)(0x80U | (cp & 0x3FU));
        sb_append_n(b, out, 4);
    }
}

/* Skip JSON value (object, array, string, number, bool, null) starting at p. */
static const char *json_skip_value(const char *p) {
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '"') {
        p++;
        while (*p) {
            if (*p == '\\' && p[1]) { p += 2; continue; }
            if (*p == '"') return p + 1;
            p++;
        }
        return p;
    }
    if (*p == '{' || *p == '[') {
        int depth = 1;
        char open = *p, close = (open == '{') ? '}' : ']';
        p++;
        while (*p && depth > 0) {
            if (*p == '"') {
                p = json_skip_value(p);
                continue;
            }
            if (*p == open) depth++;
            else if (*p == close) depth--;
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;
    return p;
}

/* Parse a JSON string starting at leading '"', decoding escapes into dst. */
static const char *json_parse_string(const char *p, char *dst, size_t dstsz) {
    sb_t sb;
    sb_init(&sb);
    if (*p != '"') return p;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case '"': case '\\': case '/': sb_append_n(&sb, p, 1); p++; break;
            case 'b': sb_append_n(&sb, "\b", 1); p++; break;
            case 'f': sb_append_n(&sb, "\f", 1); p++; break;
            case 'n': sb_append_n(&sb, "\n", 1); p++; break;
            case 'r': sb_append_n(&sb, "\r", 1); p++; break;
            case 't': sb_append_n(&sb, "\t", 1); p++; break;
            case 'u':
                if (isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2]) &&
                    isxdigit((unsigned char)p[3]) && isxdigit((unsigned char)p[4])) {
                    char hex[5] = { p[1], p[2], p[3], p[4], 0 };
                    unsigned cp = (unsigned)strtoul(hex, NULL, 16);
                    sb_append_utf8(&sb, cp);
                    p += 5;
                } else {
                    sb_append_n(&sb, "u", 1);
                    p++;
                }
                break;
            default:
                sb_append_n(&sb, p, 1);
                p++;
                break;
            }
        } else {
            sb_append_n(&sb, p, 1);
            p++;
        }
    }
    if (*p == '"') p++;
    snprintf(dst, dstsz, "%s", sb.data ? sb.data : "");
    sb_free(&sb);
    return p;
}

/*
 * Find direct member key inside JSON object spanning [obj, obj_end).
 * Returns pointer to the value token, or NULL if not present at top level of obj.
 */
static const char *json_obj_find(const char *obj, const char *obj_end, const char *key) {
    const char *p = obj;
    while (p < obj_end && isspace((unsigned char)*p)) p++;
    if (p >= obj_end || *p != '{') return NULL;
    p++;
    while (p < obj_end) {
        while (p < obj_end && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (p >= obj_end || *p == '}') break;
        if (*p != '"') break;
        char kbuf[128];
        p = json_parse_string(p, kbuf, sizeof(kbuf));
        while (p < obj_end && isspace((unsigned char)*p)) p++;
        if (p >= obj_end || *p != ':') break;
        p++;
        while (p < obj_end && isspace((unsigned char)*p)) p++;
        if (strcmp(kbuf, key) == 0) return p;
        p = json_skip_value(p);
    }
    return NULL;
}

/* Extract a top-level string member of JSON object [obj, obj_end). */
static int json_get_str(const char *obj, const char *obj_end, const char *key,
                        char *out, size_t outsz) {
    const char *v = json_obj_find(obj, obj_end, key);
    if (!v || *v != '"') return -1;
    json_parse_string(v, out, outsz);
    return 0;
}

/* Extract a top-level integer member of JSON object [obj, obj_end). */
static int json_get_long(const char *obj, const char *obj_end, const char *key, long *out) {
    const char *v = json_obj_find(obj, obj_end, key);
    if (!v) return -1;
    if (*v != '-' && !isdigit((unsigned char)*v)) return -1;
    *out = strtol(v, NULL, 10);
    return 0;
}

/* Unwrap Google's installed/web wrapper {"installed":{...}} if present. */
static const char *json_unwrap_oauth(const char *json, const char **out_end) {
    const char *end = json + strlen(json);
    const char *sub = json_obj_find(json, end, "installed");
    if (!sub || *sub != '{') sub = json_obj_find(json, end, "web");
    if (sub && *sub == '{') {
        *out_end = json_skip_value(sub);
        return sub;
    }
    *out_end = end;
    return json;
}

/* Decode HTTP/1.1 Transfer-Encoding: chunked body into out. */
static int decode_chunked(const char *raw, size_t raw_len, sb_t *out) {
    size_t pos = 0;
    while (pos < raw_len) {
        const char *eol = memmem(raw + pos, raw_len - pos, "\r\n", 2);
        if (!eol) break;
        size_t chunk_sz = (size_t)strtoul(raw + pos, NULL, 16);
        pos = (size_t)(eol - raw) + 2;
        if (chunk_sz == 0) return 0;
        if (pos + chunk_sz > raw_len) chunk_sz = raw_len - pos;
        if (sb_append_n(out, raw + pos, chunk_sz) != 0) return -1;
        pos += chunk_sz;
        if (pos + 2 <= raw_len && raw[pos] == '\r' && raw[pos + 1] == '\n') pos += 2;
    }
    return 0;
}

/*
 * Offline fixture router used when PODIUM_YTAUTH_FIXTURES is set so unit tests
 * run without external network access.
 */
static int https_fixture_call(const char *fx_dir, const char *path,
                              int *status_out, sb_t *body_out) {
    char fpath[PATH_MAX + 64];
    *status_out = 200;

    if (strcmp(path, OAUTH_DEVICE_PATH) == 0) {
        snprintf(fpath, sizeof(fpath), "%s/device_code.json", fx_dir);
    } else if (strcmp(path, OAUTH_TOKEN_PATH) == 0) {
        char pstep[PATH_MAX + 64], pending[PATH_MAX + 64];
        snprintf(pstep, sizeof(pstep), "%s/.poll_step", fx_dir);
        snprintf(pending, sizeof(pending), "%s/token_pending.json", fx_dir);
        if (access(pending, R_OK) == 0 && access(pstep, F_OK) != 0) {
            (void)write_file_atomic(pstep, "1\n", 2, 0644);
            *status_out = 428;
            snprintf(fpath, sizeof(fpath), "%s", pending);
        } else {
            snprintf(fpath, sizeof(fpath), "%s/token.json", fx_dir);
        }
    } else if (strncmp(path, "/youtube/v3/playlists", 21) == 0) {
        const char *pt = strstr(path, "pageToken=PAGE2") ? "playlists_page2.json" : "playlists_page1.json";
        snprintf(fpath, sizeof(fpath), "%s/%s", fx_dir, pt);
    } else if (strncmp(path, "/youtube/v3/playlistItems", 25) == 0) {
        const char *pt = strstr(path, "pageToken=PAGE2") ? "items_page2.json" : "items_page1.json";
        snprintf(fpath, sizeof(fpath), "%s/%s", fx_dir, pt);
    } else {
        fprintf(stderr, "podium-ytauth: unknown fixture route: %s\n", path);
        return -1;
    }

    size_t len = 0;
    char *txt = read_file_str(fpath, &len);
    if (!txt) {
        fprintf(stderr, "podium-ytauth: missing fixture %s\n", fpath);
        return -1;
    }
    sb_append_n(body_out, txt, len);
    free(txt);
    return 0;
}

/*
 * Perform an HTTPS/1.1 request with full certificate chain + hostname verification.
 * Returns 0 if a complete HTTP response was read (*status_out, *body_out filled),
 * or -1 on network / TLS verification / certificate store error.
 */
static int https_request(const char *method, const char *host, const char *path,
                         const char *bearer, const char *content_type,
                         const char *post_body, int *status_out, sb_t *body_out) {
    sb_init(body_out);
    *status_out = 0;

    const char *fx = getenv("PODIUM_YTAUTH_FIXTURES");
    if (fx && *fx) {
        return https_fixture_call(fx, path, status_out, body_out);
    }

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "443", &hints, &res) != 0 || !res) {
        fprintf(stderr, "podium-ytauth: DNS lookup failed for %s\n", host);
        return -1;
    }

    int fd = -1;
    for (struct addrinfo *rp = res; rp; rp = rp->ai_next) {
        fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv = { .tv_sec = 20, .tv_usec = 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        fprintf(stderr, "podium-ytauth: TCP connect failed for %s:443\n", host);
        return -1;
    }

    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) {
        close(fd);
        return -1;
    }
    const char *cafile = getenv("PODIUM_YTAUTH_CAFILE");
    int ca_ok = 0;
    if (cafile && *cafile) {
        ca_ok = SSL_CTX_load_verify_locations(ctx, cafile, NULL);
    } else {
        ca_ok = SSL_CTX_set_default_verify_paths(ctx);
        /* Fallback explicitly to /etc/ssl/certs directory present on Y2Linux */
        if (!ca_ok || access("/etc/ssl/certs", R_OK) == 0) {
            if (SSL_CTX_load_verify_locations(ctx, NULL, "/etc/ssl/certs")) ca_ok = 1;
        }
    }
    if (!ca_ok) {
        fprintf(stderr, "podium-ytauth: no CA certificate store available for TLS verification\n");
        SSL_CTX_free(ctx);
        close(fd);
        return -1;
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);

    SSL *ssl = SSL_new(ctx);
    if (!ssl) {
        SSL_CTX_free(ctx);
        close(fd);
        return -1;
    }
    SSL_set_tlsext_host_name(ssl, host);
    if (SSL_set1_host(ssl, host) != 1) {
        fprintf(stderr, "podium-ytauth: hostname verify setup failed for %s\n", host);
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        close(fd);
        return -1;
    }
    SSL_set_fd(ssl, fd);
    if (SSL_connect(ssl) != 1) {
        long vr = SSL_get_verify_result(ssl);
        fprintf(stderr, "podium-ytauth: TLS handshake failed for %s (verify=%ld)\n", host, vr);
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        close(fd);
        return -1;
    }

    sb_t req;
    sb_init(&req);
    sb_appendf(&req, "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: podium-ytauth/1.0\r\nConnection: close\r\n",
               method, path, host);
    if (bearer && *bearer) {
        sb_appendf(&req, "Authorization: Bearer %s\r\n", bearer);
    }
    if (post_body) {
        size_t blen = strlen(post_body);
        if (content_type && *content_type) {
            sb_appendf(&req, "Content-Type: %s\r\n", content_type);
        }
        sb_appendf(&req, "Content-Length: %zu\r\n", blen);
    }
    sb_append_n(&req, "\r\n", 2);
    if (post_body && *post_body) {
        sb_append_n(&req, post_body, strlen(post_body));
    }

    size_t sent = 0;
    while (sent < req.len) {
        int w = SSL_write(ssl, req.data + sent, (int)(req.len - sent));
        if (w <= 0) {
            sb_free(&req);
            SSL_free(ssl);
            SSL_CTX_free(ctx);
            close(fd);
            return -1;
        }
        sent += (size_t)w;
    }
    sb_free(&req);

    sb_t raw;
    sb_init(&raw);
    char buf[4096];
    for (;;) {
        int n = SSL_read(ssl, buf, sizeof(buf));
        if (n <= 0) break;
        if (sb_append_n(&raw, buf, (size_t)n) != 0) {
            sb_free(&raw);
            SSL_free(ssl);
            SSL_CTX_free(ctx);
            close(fd);
            return -1;
        }
    }

    SSL_shutdown(ssl);
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    close(fd);

    if (!raw.data) {
        sb_free(&raw);
        return -1;
    }
    const char *sep = memmem(raw.data, raw.len, "\r\n\r\n", 4);
    if (!sep) {
        sb_free(&raw);
        return -1;
    }
    size_t hdr_len = (size_t)(sep - raw.data);
    const char *sp = memchr(raw.data, ' ', hdr_len);
    *status_out = sp ? atoi(sp + 1) : 0;

    int is_chunked = 0;
    const char *line = raw.data;
    while (line < sep) {
        const char *eol = memmem(line, (size_t)(sep - line), "\r\n", 2);
        size_t llen = eol ? (size_t)(eol - line) : (size_t)(sep - line);
        if (llen >= 26 && strncasecmp(line, "Transfer-Encoding:", 18) == 0 &&
            memmem(line, llen, "chunked", 7) != NULL) {
            is_chunked = 1;
        }
        if (!eol) break;
        line = eol + 2;
    }

    const char *body = sep + 4;
    size_t blen = raw.len - (size_t)(body - raw.data);
    int rc = 0;
    if (is_chunked) {
        rc = decode_chunked(body, blen, body_out);
    } else {
        rc = sb_append_n(body_out, body, blen);
    }
    sb_free(&raw);
    return rc;
}

/* Load OAuth client_id and client_secret from config file or environment. */
static int load_oauth_client(oauth_client_t *c) {
    memset(c, 0, sizeof(*c));
    const char *eid = getenv("PODIUM_YTAUTH_CLIENT_ID");
    const char *esec = getenv("PODIUM_YTAUTH_CLIENT_SECRET");
    if (eid && *eid) {
        snprintf(c->client_id, sizeof(c->client_id), "%s", eid);
        if (esec) snprintf(c->client_secret, sizeof(c->client_secret), "%s", esec);
        return 0;
    }
    const char *path = cfg_path("PODIUM_YTAUTH_OAUTH", DEFAULT_OAUTH_PATH);
    char *txt = read_file_str(path, NULL);
    if (!txt) {
        fprintf(stderr, "podium-ytauth: missing OAuth client config at %s (TV/Limited Input client_id required)\n", path);
        return -1;
    }
    const char *end = NULL;
    const char *obj = json_unwrap_oauth(txt, &end);
    int ok = json_get_str(obj, end, "client_id", c->client_id, sizeof(c->client_id));
    (void)json_get_str(obj, end, "client_secret", c->client_secret, sizeof(c->client_secret));
    free(txt);
    if (ok != 0 || !c->client_id[0]) {
        fprintf(stderr, "podium-ytauth: %s does not contain client_id\n", path);
        return -1;
    }
    return 0;
}

/* Persist access_token, refresh_token, and expires_at with mode 0600. */
static int save_token(const oauth_token_t *tok) {
    sb_t json;
    sb_init(&json);
    sb_append_n(&json, "{\n  \"access_token\": \"", 21);
    sb_append_json_str(&json, tok->access_token);
    sb_append_n(&json, "\",\n  \"refresh_token\": \"", 23);
    sb_append_json_str(&json, tok->refresh_token);
    sb_appendf(&json, "\",\n  \"expires_at\": %ld\n}\n", tok->expires_at);
    const char *path = cfg_path("PODIUM_YTAUTH_TOKEN", DEFAULT_TOKEN_PATH);
    int rc = write_file_atomic(path, json.data, json.len, 0600);
    sb_free(&json);
    return rc;
}

/* Load saved OAuth token file; returns 0 on success. */
static int load_token(oauth_token_t *tok) {
    memset(tok, 0, sizeof(*tok));
    const char *path = cfg_path("PODIUM_YTAUTH_TOKEN", DEFAULT_TOKEN_PATH);
    char *txt = read_file_str(path, NULL);
    if (!txt) return -1;
    const char *end = txt + strlen(txt);
    (void)json_get_str(txt, end, "access_token", tok->access_token, sizeof(tok->access_token));
    (void)json_get_str(txt, end, "refresh_token", tok->refresh_token, sizeof(tok->refresh_token));
    (void)json_get_long(txt, end, "expires_at", &tok->expires_at);
    free(txt);
    return (tok->access_token[0] || tok->refresh_token[0]) ? 0 : -1;
}

/* Write login state JSON into /run/podium/youtube-login.json for UI status. */
static void write_login_state(const char *state, const char *user_code,
                              const char *url, long expires_in, const char *err) {
    sb_t j;
    sb_init(&j);
    sb_append_n(&j, "{\"state\":\"", 10);
    sb_append_json_str(&j, state);
    sb_append_n(&j, "\",\"user_code\":\"", 15);
    sb_append_json_str(&j, user_code);
    sb_append_n(&j, "\",\"verification_url\":\"", 22);
    sb_append_json_str(&j, url);
    sb_appendf(&j, "\",\"expires_in\":%ld", expires_in);
    if (err && *err) {
        sb_append_n(&j, ",\"error\":\"", 10);
        sb_append_json_str(&j, err);
        sb_append_n(&j, "\"", 1);
    }
    sb_append_n(&j, "}\n", 2);
    (void)write_file_atomic(cfg_path("PODIUM_YTAUTH_LOGIN", DEFAULT_LOGIN_PATH),
                            j.data, j.len, 0644);
    sb_free(&j);
}

/* Obtain an active access token, refreshing via refresh_token when near expiry. */
static int ensure_access_token(oauth_token_t *tok) {
    if (load_token(tok) != 0) {
        fprintf(stderr, "podium-ytauth: not signed in (run podium-ytauth login)\n");
        return -1;
    }
    time_t now = time(NULL);
    if (tok->access_token[0] && (tok->expires_at == 0 || now < tok->expires_at - 60)) {
        return 0;
    }
    if (!tok->refresh_token[0]) {
        return tok->access_token[0] ? 0 : -1;
    }
    oauth_client_t cli;
    if (load_oauth_client(&cli) != 0) return -1;

    sb_t body;
    sb_init(&body);
    sb_append_n(&body, "client_id=", 10);
    sb_append_urlencode(&body, cli.client_id);
    if (cli.client_secret[0]) {
        sb_append_n(&body, "&client_secret=", 15);
        sb_append_urlencode(&body, cli.client_secret);
    }
    sb_append_n(&body, "&refresh_token=", 15);
    sb_append_urlencode(&body, tok->refresh_token);
    sb_append_n(&body, "&grant_type=refresh_token", 25);

    int status = 0;
    sb_t resp;
    int rc = https_request("POST", OAUTH_HOST, OAUTH_TOKEN_PATH, NULL,
                           "application/x-www-form-urlencoded", body.data, &status, &resp);
    sb_free(&body);
    if (rc != 0 || status != 200) {
        sb_free(&resp);
        fprintf(stderr, "podium-ytauth: token refresh failed (HTTP %d)\n", status);
        return -1;
    }
    const char *end = resp.data + resp.len;
    long exp_in = 3600;
    if (json_get_str(resp.data, end, "access_token", tok->access_token, sizeof(tok->access_token)) != 0) {
        sb_free(&resp);
        return -1;
    }
    (void)json_get_long(resp.data, end, "expires_in", &exp_in);
    tok->expires_at = (long)time(NULL) + exp_in;
    sb_free(&resp);
    (void)save_token(tok);
    return 0;
}

/* Execute `podium-ytauth login`: device code request + polling until authorized. */
static int cmd_login(void) {
    oauth_client_t cli;
    if (load_oauth_client(&cli) != 0) return 1;

    sb_t body;
    sb_init(&body);
    sb_append_n(&body, "client_id=", 10);
    sb_append_urlencode(&body, cli.client_id);
    sb_append_n(&body, "&scope=", 7);
    sb_append_urlencode(&body, OAUTH_SCOPE);

    int status = 0;
    sb_t resp;
    int rc = https_request("POST", OAUTH_HOST, OAUTH_DEVICE_PATH, NULL,
                           "application/x-www-form-urlencoded", body.data, &status, &resp);
    sb_free(&body);
    if (rc != 0 || status != 200) {
        fprintf(stderr, "podium-ytauth: device code request failed (HTTP %d): %s\n",
                status, resp.data ? resp.data : "");
        sb_free(&resp);
        return 1;
    }

    char device_code[512] = "", user_code[64] = "", url[256] = "";
    long expires_in = 1800, interval = 5;
    const char *end = resp.data + resp.len;
    if (json_get_str(resp.data, end, "device_code", device_code, sizeof(device_code)) != 0 ||
        json_get_str(resp.data, end, "user_code", user_code, sizeof(user_code)) != 0) {
        fprintf(stderr, "podium-ytauth: malformed device code response\n");
        sb_free(&resp);
        return 1;
    }
    if (json_get_str(resp.data, end, "verification_url", url, sizeof(url)) != 0) {
        (void)json_get_str(resp.data, end, "verification_uri", url, sizeof(url));
    }
    if (!url[0]) snprintf(url, sizeof(url), "https://www.google.com/device");
    (void)json_get_long(resp.data, end, "expires_in", &expires_in);
    (void)json_get_long(resp.data, end, "interval", &interval);
    if (interval < 1) interval = 5;
    sb_free(&resp);

    write_login_state("pending", user_code, url, expires_in, NULL);
    printf("Go to %s and enter %s\n", url, user_code);
    fflush(stdout);

    int fast_poll = getenv("PODIUM_YTAUTH_FIXTURES") != NULL;
    time_t deadline = time(NULL) + expires_in;
    while (time(NULL) < deadline) {
        if (fast_poll) usleep(10000);
        else sleep((unsigned)interval);

        sb_t treq, tresp;
        sb_init(&treq);
        sb_append_n(&treq, "client_id=", 10);
        sb_append_urlencode(&treq, cli.client_id);
        if (cli.client_secret[0]) {
            sb_append_n(&treq, "&client_secret=", 15);
            sb_append_urlencode(&treq, cli.client_secret);
        }
        sb_append_n(&treq, "&device_code=", 13);
        sb_append_urlencode(&treq, device_code);
        sb_append_n(&treq, "&grant_type=", 12);
        sb_append_urlencode(&treq, "urn:ietf:params:oauth:grant-type:device_code");

        int tstat = 0;
        rc = https_request("POST", OAUTH_HOST, OAUTH_TOKEN_PATH, NULL,
                           "application/x-www-form-urlencoded", treq.data, &tstat, &tresp);
        sb_free(&treq);
        if (rc != 0) {
            sb_free(&tresp);
            write_login_state("error", user_code, url, 0, "network");
            return 1;
        }
        const char *tend = tresp.data + tresp.len;
        if (tstat == 200) {
            oauth_token_t tok;
            memset(&tok, 0, sizeof(tok));
            long exp = 3600;
            if (json_get_str(tresp.data, tend, "access_token", tok.access_token, sizeof(tok.access_token)) == 0) {
                (void)json_get_str(tresp.data, tend, "refresh_token", tok.refresh_token, sizeof(tok.refresh_token));
                (void)json_get_long(tresp.data, tend, "expires_in", &exp);
                tok.expires_at = (long)time(NULL) + exp;
                sb_free(&tresp);
                if (save_token(&tok) != 0) {
                    fprintf(stderr, "podium-ytauth: cannot save token\n");
                    return 1;
                }
                write_login_state("authorized", user_code, url, exp, NULL);
                printf("Signed in.\n");
                return 0;
            }
        }
        char err[64] = "";
        (void)json_get_str(tresp.data, tend, "error", err, sizeof(err));
        sb_free(&tresp);
        if (strcmp(err, "authorization_pending") == 0) continue;
        if (strcmp(err, "slow_down") == 0) {
            interval += 5;
            continue;
        }
        write_login_state("error", user_code, url, 0, err[0] ? err : "failed");
        fprintf(stderr, "podium-ytauth: authorization failed: %s\n", err[0] ? err : "http_error");
        return 1;
    }

    write_login_state("expired", user_code, url, 0, "expired_token");
    fprintf(stderr, "podium-ytauth: authorization code expired\n");
    return 1;
}

static int cmd_logout(void) {
    (void)unlink(cfg_path("PODIUM_YTAUTH_TOKEN", DEFAULT_TOKEN_PATH));
    (void)unlink(cfg_path("PODIUM_YTAUTH_LOGIN", DEFAULT_LOGIN_PATH));
    printf("Signed out.\n");
    return 0;
}

static int cmd_status(void) {
    const char *oauth_p = cfg_path("PODIUM_YTAUTH_OAUTH", DEFAULT_OAUTH_PATH);
    const char *tok_p = cfg_path("PODIUM_YTAUTH_TOKEN", DEFAULT_TOKEN_PATH);
    int has_client = (getenv("PODIUM_YTAUTH_CLIENT_ID") && *getenv("PODIUM_YTAUTH_CLIENT_ID")) ||
                     (access(oauth_p, R_OK) == 0);
    printf("oauth_client: %s\n", has_client ? oauth_p : "missing");
    oauth_token_t tok;
    if (load_token(&tok) == 0) {
        printf("auth: signed in (%s)\n", tok_p);
    } else {
        printf("auth: not signed in\n");
    }
    return 0;
}

/* Strip tabs/newlines so TSV fields stay single-line and well-formed. */
static void sanitize_tsv_field(char *s) {
    for (; *s; s++) {
        if (*s == '\t' || *s == '\n' || *s == '\r') *s = ' ';
    }
}

/* Walk "items": [ { ... }, ... ] array in YouTube API JSON, issuing callback data. */
static int cmd_playlists(void) {
    oauth_token_t tok;
    if (ensure_access_token(&tok) != 0) return 1;

    /* Always include virtual Liked videos playlist row at the top. */
    printf("LL\t0\tLiked videos\n");

    char page_tok[128] = "";
    for (;;) {
        sb_t path;
        sb_init(&path);
        sb_append_cstr(&path, "/youtube/v3/playlists?mine=true&part=snippet,contentDetails&maxResults=50");
        if (page_tok[0]) {
            sb_append_cstr(&path, "&pageToken=");
            sb_append_urlencode(&path, page_tok);
        }

        int status = 0;
        sb_t resp;
        int rc = https_request("GET", YT_API_HOST, path.data, tok.access_token,
                               NULL, NULL, &status, &resp);
        sb_free(&path);
        if (rc != 0 || status != 200) {
            fprintf(stderr, "podium-ytauth: playlists request failed (HTTP %d)\n", status);
            sb_free(&resp);
            return 1;
        }

        const char *end = resp.data + resp.len;
        const char *items = json_obj_find(resp.data, end, "items");
        if (items && *items == '[') {
            const char *p = items + 1;
            const char *arr_end = json_skip_value(items);
            while (p < arr_end) {
                while (p < arr_end && (isspace((unsigned char)*p) || *p == ',')) p++;
                if (p >= arr_end || *p == ']') break;
                if (*p != '{') break;
                const char *oend = json_skip_value(p);
                char id[128] = "", title[256] = "";
                long count = 0;
                (void)json_get_str(p, oend, "id", id, sizeof(id));
                const char *snip = json_obj_find(p, oend, "snippet");
                if (snip && *snip == '{') {
                    (void)json_get_str(snip, json_skip_value(snip), "title", title, sizeof(title));
                }
                const char *det = json_obj_find(p, oend, "contentDetails");
                if (det && *det == '{') {
                    (void)json_get_long(det, json_skip_value(det), "itemCount", &count);
                }
                sanitize_tsv_field(id);
                sanitize_tsv_field(title);
                if (id[0]) printf("%s\t%ld\t%s\n", id, count, title[0] ? title : id);
                p = oend;
            }
        }
        page_tok[0] = '\0';
        (void)json_get_str(resp.data, end, "nextPageToken", page_tok, sizeof(page_tok));
        sb_free(&resp);
        if (!page_tok[0]) break;
    }
    return 0;
}

static int cmd_items(const char *playlist_id) {
    if (!playlist_id || !*playlist_id) return 2;
    oauth_token_t tok;
    if (ensure_access_token(&tok) != 0) return 1;

    char page_tok[128] = "";
    for (;;) {
        sb_t path;
        sb_init(&path);
        sb_append_cstr(&path, "/youtube/v3/playlistItems?playlistId=");
        sb_append_urlencode(&path, playlist_id);
        sb_append_cstr(&path, "&part=contentDetails,snippet&maxResults=50");
        if (page_tok[0]) {
            sb_append_cstr(&path, "&pageToken=");
            sb_append_urlencode(&path, page_tok);
        }

        int status = 0;
        sb_t resp;
        int rc = https_request("GET", YT_API_HOST, path.data, tok.access_token,
                               NULL, NULL, &status, &resp);
        sb_free(&path);
        if (rc != 0 || status != 200) {
            fprintf(stderr, "podium-ytauth: playlistItems failed (HTTP %d)\n", status);
            sb_free(&resp);
            return 1;
        }

        const char *end = resp.data + resp.len;
        const char *items = json_obj_find(resp.data, end, "items");
        if (items && *items == '[') {
            const char *p = items + 1;
            const char *arr_end = json_skip_value(items);
            while (p < arr_end) {
                while (p < arr_end && (isspace((unsigned char)*p) || *p == ',')) p++;
                if (p >= arr_end || *p == ']') break;
                if (*p != '{') break;
                const char *oend = json_skip_value(p);
                char vid[64] = "";
                const char *det = json_obj_find(p, oend, "contentDetails");
                if (det && *det == '{') {
                    (void)json_get_str(det, json_skip_value(det), "videoId", vid, sizeof(vid));
                }
                if (!vid[0]) {
                    const char *snip = json_obj_find(p, oend, "snippet");
                    if (snip && *snip == '{') {
                        const char *send = json_skip_value(snip);
                        const char *rid = json_obj_find(snip, send, "resourceId");
                        if (rid && *rid == '{') {
                            (void)json_get_str(rid, json_skip_value(rid), "videoId", vid, sizeof(vid));
                        }
                    }
                }
                if (vid[0]) printf("%s\n", vid);
                p = oend;
            }
        }
        page_tok[0] = '\0';
        (void)json_get_str(resp.data, end, "nextPageToken", page_tok, sizeof(page_tok));
        sb_free(&resp);
        if (!page_tok[0]) break;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: podium-ytauth login|logout|status|playlists|items ID\n");
        return 2;
    }
    if (strcmp(argv[1], "login") == 0) return cmd_login();
    if (strcmp(argv[1], "logout") == 0) return cmd_logout();
    if (strcmp(argv[1], "status") == 0) return cmd_status();
    if (strcmp(argv[1], "playlists") == 0) return cmd_playlists();
    if (strcmp(argv[1], "items") == 0 && argc >= 3) return cmd_items(argv[2]);
    fprintf(stderr, "usage: podium-ytauth login|logout|status|playlists|items ID\n");
    return 2;
}
