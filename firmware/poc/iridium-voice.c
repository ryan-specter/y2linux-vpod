/*
 * iridium-voice: lightweight Gemini voice typing & intelligent terminal assistant
 * for the Iridium desktop on the Innioasis Y2 (MT6582 ARMv7, 926 MB RAM).
 *
 * Designed for minimal RAM (< 2 MB RSS idle) and zero Python/Node runtime
 * dependencies on the host system. Uses /usr/bin/curl for HTTPS/TLS calls to
 * Google APIs, /usr/bin/arecord for audio capture when a non-FM capture device
 * is available, raw Unix-socket X11 protocol to inspect the active window, and
 * /run/iridium/type.fifo + /run/iridium/hud.fifo (served by iridium-pointer) to
 * type into the focused X11 window with floating HUD status banners.
 *
 * Authentication (/data/iridium/gemini/config.json, mode 0600, or GEMINI_API_KEY):
 *   1. Google AI Studio API Key (x-goog-api-key) — 1-step connect.
 *   2. Google OAuth 2.0 Authorization Code + PKCE (S256) — refreshes access
 *      tokens automatically via refresh_token (Authorization: Bearer).
 *
 * Intelligent input strategy (current Gemini Interactions API v1beta):
 *   - Default Auto Mode (gemini-4-hydrogen, or gemini-3.5-flash-lite): sends
 *     audio + active X11 window context and uses structured JSON output to:
 *       * carry dictated prose verbatim into browsers/forms/editors, OR
 *       * formulate safe Alpine armv7 shell commands when focused on a terminal
 *         (staging at the prompt by default unless read-only "run ..." asked).
 *   - Verbatim Mode (gemini-3.5-transcribe): uploads audio to Files API and
 *     runs dedicated ASR transcription for pure dictation.
 *   - Terminal Agent (terminal-agent): multi-turn stateful Interactions API
 *     loop with run_shell function calling and explicit [y/N] confirmation.
 *
 * Hard C-level safety guardrails block automatic Enter/execution of destructive
 * disk/partition/rm commands regardless of model output.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define GEMINI_DIR          "/data/iridium/gemini"
#define GEMINI_CFG_PATH     GEMINI_DIR "/config.json"
#define GEMINI_OFF_FLAG     "/data/iridium/gemini-off"
#define RUN_DIR             "/run/iridium"
#define TYPE_FIFO           RUN_DIR "/type.fifo"
#define HUD_FIFO            RUN_DIR "/hud.fifo"
#define VOICE_CMD_FIFO      RUN_DIR "/voice.cmd"
#define TMP_WAV_PATH        "/tmp/iridium-voice-rec.wav"
#define TMP_RESP_PATH       "/tmp/iridium-voice-resp.json"
#define TMP_REQ_PATH        "/tmp/iridium-voice-req.json"
#define DEFAULT_X_SOCK      "/data/iridium/desktop/tmp/.X11-unix/X0"
#define DEFAULT_PORT        7420
#define DEFAULT_MODEL       "gemini-4-hydrogen"
#define FAST_MODEL          "gemini-3.5-flash-lite"
#define TRANSCRIBE_MODEL    "gemini-3.5-transcribe"
#define API_REV_HDR         "Api-Revision: 2026-05-20"
#define INTERACTIONS_URL    "https://generativelanguage.googleapis.com/v1beta/interactions"
#define FILES_UPLOAD_URL    "https://generativelanguage.googleapis.com/upload/v1beta/files?uploadType=media"
#define MODELS_URL          "https://generativelanguage.googleapis.com/v1/models?pageSize=5"
#define OAUTH_AUTH_URL      "https://accounts.google.com/o/oauth2/v2/auth"
#define OAUTH_TOKEN_URL     "https://oauth2.googleapis.com/token"
#define OAUTH_SCOPES        "https://www.googleapis.com/auth/generative-language.retriever https://www.googleapis.com/auth/cloud-platform"
#define MAX_HTTP_REQ        (2 * 1024 * 1024)   /* Cap HTTP body at 2 MiB on 926 MB RAM Y2 */
#define MAX_REC_SECS        15                  /* 15 s 16 kHz mono WAV = ~480 KB */
#define HTTP_TIMEOUT_S      25                  /* Bounded curl network timeout */

static volatile sig_atomic_t g_quit;
static const char *g_cfg_path = GEMINI_CFG_PATH;
static const char *g_xsock_path = DEFAULT_X_SOCK;

static void on_sig(int sig) { (void)sig; g_quit = 1; }

/* ---- Growable byte buffer & string helpers ---- */

typedef struct {
    char *data;
    size_t len, cap;
} StrBuf;

/* Append len bytes from p to sb, growing geometrically. Returns 0 or -1 on OOM. */
static int sb_append(StrBuf *sb, const char *p, size_t len)
{
    if (sb->len + len + 1 > sb->cap) {
        size_t ncap = sb->cap ? sb->cap * 2 : 1024;
        while (ncap < sb->len + len + 1) ncap *= 2;
        char *nd = realloc(sb->data, ncap);
        if (!nd) return -1;
        sb->data = nd;
        sb->cap = ncap;
    }
    if (len) memcpy(sb->data + sb->len, p, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
    return 0;
}

static int sb_adds(StrBuf *sb, const char *s)
{
    return s ? sb_append(sb, s, strlen(s)) : 0;
}

static void sb_free(StrBuf *sb)
{
    free(sb->data);
    sb->data = NULL;
    sb->len = sb->cap = 0;
}

/* Append s escaped as a JSON string literal (including surrounding quotes). */
static int sb_add_json_str(StrBuf *sb, const char *s)
{
    if (!s) s = "";
    if (sb_adds(sb, "\"") < 0) return -1;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        char esc[8];
        switch (*p) {
        case '"':  if (sb_adds(sb, "\\\"") < 0) return -1; break;
        case '\\': if (sb_adds(sb, "\\\\") < 0) return -1; break;
        case '\b': if (sb_adds(sb, "\\b") < 0) return -1; break;
        case '\f': if (sb_adds(sb, "\\f") < 0) return -1; break;
        case '\n': if (sb_adds(sb, "\\n") < 0) return -1; break;
        case '\r': if (sb_adds(sb, "\\r") < 0) return -1; break;
        case '\t': if (sb_adds(sb, "\\t") < 0) return -1; break;
        default:
            if (*p < 0x20) {
                snprintf(esc, sizeof esc, "\\u%04x", *p);
                if (sb_adds(sb, esc) < 0) return -1;
            } else {
                if (sb_append(sb, (const char *)p, 1) < 0) return -1;
            }
            break;
        }
    }
    return sb_adds(sb, "\"");
}

/* Read an entire file into a NUL-terminated heap buffer (capped at max_bytes). */
static char *read_file_cap(const char *path, size_t max_bytes, size_t *out_len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0 || (size_t)st.st_size > max_bytes) {
        close(fd);
        return NULL;
    }
    size_t sz = (size_t)st.st_size;
    char *buf = malloc(sz + 1);
    if (!buf) { close(fd); return NULL; }
    size_t got = 0;
    while (got < sz) {
        ssize_t n = read(fd, buf + got, sz - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    buf[got] = '\0';
    if (out_len) *out_len = got;
    return buf;
}

/* Atomically write buf[0..len) to path with file mode. Returns 0 or -1. */
static int write_file_atomic(const char *path, const void *buf, size_t len, mode_t mode)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s.tmp.%ld", path, (long)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, (const char *)buf + off, len - off);
        if (n <= 0) { close(fd); unlink(tmp); return -1; }
        off += (size_t)n;
    }
    if (fchmod(fd, mode) < 0) { /* best effort */ }
    close(fd);
    if (rename(tmp, path) < 0) { unlink(tmp); return -1; }
    return 0;
}

/* ---- Base64 + Base64url + SHA-256 (for audio payloads and OAuth PKCE S256) ---- */

static const char B64_STD[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char B64_URL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

/* Append standard or URL-safe Base64 encoding of src[0..len) to sb. */
static int sb_add_b64(StrBuf *sb, const uint8_t *src, size_t len, int url_safe)
{
    const char *tbl = url_safe ? B64_URL : B64_STD;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t a = src[i];
        uint32_t b = (i + 1 < len) ? src[i + 1] : 0;
        uint32_t c = (i + 2 < len) ? src[i + 2] : 0;
        uint32_t v = (a << 16) | (b << 8) | c;
        char out[4] = {
            tbl[(v >> 18) & 63],
            tbl[(v >> 12) & 63],
            (i + 1 < len) ? tbl[(v >> 6) & 63] : '=',
            (i + 2 < len) ? tbl[v & 63] : '=',
        };
        size_t n = 4;
        if (url_safe) {
            if (i + 2 >= len) n = 3;
            if (i + 1 >= len) n = 2;
        }
        if (sb_append(sb, out, n) < 0) return -1;
    }
    return 0;
}

/* Minimal RFC 6234 SHA-256 digest (32 bytes) for OAuth 2.0 PKCE S256 challenge. */
static void sha256_bytes(const uint8_t *data, size_t len, uint8_t out[32])
{
    static const uint32_t K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    uint32_t h[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    size_t padded = ((len + 9 + 63) / 64) * 64;
    uint8_t *msg = calloc(1, padded);
    if (!msg) return;
    memcpy(msg, data, len);
    msg[len] = 0x80;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++)
        msg[padded - 1 - i] = (uint8_t)(bits >> (8 * i));

    for (size_t off = 0; off < padded; off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)msg[off + i * 4] << 24) | ((uint32_t)msg[off + i * 4 + 1] << 16) |
                   ((uint32_t)msg[off + i * 4 + 2] << 8) | msg[off + i * 4 + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = ((w[i-15] >> 7) | (w[i-15] << 25)) ^ ((w[i-15] >> 18) | (w[i-15] << 14)) ^ (w[i-15] >> 3);
            uint32_t s1 = ((w[i-2] >> 17) | (w[i-2] << 15)) ^ ((w[i-2] >> 19) | (w[i-2] << 13)) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], hh=h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = ((e >> 6) | (e << 26)) ^ ((e >> 11) | (e << 21)) ^ ((e >> 25) | (e << 7));
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = ((a >> 2) | (a << 30)) ^ ((a >> 13) | (a << 19)) ^ ((a >> 22) | (a << 10));
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    free(msg);
    for (int i = 0; i < 8; i++) {
        out[i*4]   = (uint8_t)(h[i] >> 24);
        out[i*4+1] = (uint8_t)(h[i] >> 16);
        out[i*4+2] = (uint8_t)(h[i] >> 8);
        out[i*4+3] = (uint8_t)h[i];
    }
}

/* ---- Minimal, strict JSON navigation & string unescaping ---- */

static const char *skip_ws(const char *p)
{
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

/* Decode a JSON string literal starting at opening '"'; returns pointer past closing '"'. */
static const char *json_parse_str(const char *p, StrBuf *out)
{
    if (!p || *p != '"') return NULL;
    p++;
    if (out) { out->len = 0; if (out->data) out->data[0] = '\0'; }
    while (*p && *p != '"') {
        if (*p == '\\') {
            p++;
            if (!*p) return NULL;
            char ch = *p;
            if (ch == 'n') ch = '\n';
            else if (ch == 'r') ch = '\r';
            else if (ch == 't') ch = '\t';
            else if (ch == 'b') ch = '\b';
            else if (ch == 'f') ch = '\f';
            else if (ch == 'u' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2]) &&
                     isxdigit((unsigned char)p[3]) && isxdigit((unsigned char)p[4])) {
                unsigned code = 0;
                for (int i = 1; i <= 4; i++) {
                    code <<= 4;
                    char x = p[i];
                    code |= (unsigned)(x >= '0' && x <= '9' ? x - '0' :
                                       (x >= 'a' && x <= 'f' ? x - 'a' + 10 : x - 'A' + 10));
                }
                p += 4;
                if (out) {
                    if (code < 0x80) { char c = (char)code; sb_append(out, &c, 1); }
                    else if (code < 0x800) {
                        char u[2] = { (char)(0xc0 | (code >> 6)), (char)(0x80 | (code & 0x3f)) };
                        sb_append(out, u, 2);
                    } else {
                        char u[3] = { (char)(0xe0 | (code >> 12)), (char)(0x80 | ((code >> 6) & 0x3f)),
                                      (char)(0x80 | (code & 0x3f)) };
                        sb_append(out, u, 3);
                    }
                }
                p++;
                continue;
            }
            if (out) sb_append(out, &ch, 1);
            p++;
        } else {
            if (out) sb_append(out, p, 1);
            p++;
        }
    }
    return (*p == '"') ? p + 1 : NULL;
}

/* Skip any complete JSON value starting at p; returns pointer after value or NULL. */
static const char *json_skip_val(const char *p)
{
    p = skip_ws(p);
    if (!p || !*p) return NULL;
    if (*p == '"') return json_parse_str(p, NULL);
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p = json_parse_str(p, NULL);
                if (!p) return NULL;
                continue;
            }
            if (*p == open) depth++;
            else if (*p == close && --depth == 0) return p + 1;
            p++;
        }
        return NULL;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;
    return p;
}

/* Look up top-level key in a JSON object; returns pointer to value start or NULL. */
static const char *json_obj_get(const char *obj, const char *key)
{
    const char *p = skip_ws(obj);
    if (!p || *p != '{') return NULL;
    p = skip_ws(p + 1);
    StrBuf kbuf = {0};
    while (p && *p && *p != '}') {
        p = skip_ws(p);
        if (*p == ',') { p = skip_ws(p + 1); continue; }
        if (*p != '"') break;
        p = json_parse_str(p, &kbuf);
        p = skip_ws(p);
        if (!p || *p != ':') break;
        p = skip_ws(p + 1);
        if (kbuf.data && strcmp(kbuf.data, key) == 0) {
            sb_free(&kbuf);
            return p;
        }
        p = json_skip_val(p);
    }
    sb_free(&kbuf);
    return NULL;
}

static int json_get_str(const char *obj, const char *key, char *out, size_t len)
{
    const char *v = json_obj_get(obj, key);
    if (!v || *v != '"') return -1;
    StrBuf sb = {0};
    if (!json_parse_str(v, &sb)) { sb_free(&sb); return -1; }
    snprintf(out, len, "%s", sb.data ? sb.data : "");
    sb_free(&sb);
    return 0;
}

static int json_get_bool(const char *obj, const char *key, int defval)
{
    const char *v = skip_ws(json_obj_get(obj, key));
    if (!v) return defval;
    if (!strncmp(v, "true", 4)) return 1;
    if (!strncmp(v, "false", 5)) return 0;
    return defval;
}

static long long json_get_i64(const char *obj, const char *key, long long defval)
{
    const char *v = skip_ws(json_obj_get(obj, key));
    if (!v || (!isdigit((unsigned char)*v) && *v != '-')) return defval;
    return strtoll(v, NULL, 10);
}

/*
 * Extract concatenated output text from a current Gemini Interactions API
 * response (steps[] -> type == "model_output" -> content[] -> type == "text").
 * Also checks top-level "error.message" if present. Returns 0 on success, -1 on error.
 */
static int gemini_extract_text(const char *resp, StrBuf *out, char *errbuf, size_t errlen)
{
    const char *err = json_obj_get(resp, "error");
    if (err && *err == '{') {
        char msg[384] = "Gemini API error";
        json_get_str(err, "message", msg, sizeof msg);
        snprintf(errbuf, errlen, "%s", msg);
        return -1;
    }
    const char *steps = skip_ws(json_obj_get(resp, "steps"));
    if (!steps || *steps != '[') {
        snprintf(errbuf, errlen, "missing steps[] in Gemini response");
        return -1;
    }
    const char *p = skip_ws(steps + 1);
    int found = 0;
    while (p && *p && *p != ']') {
        if (*p == ',') { p = skip_ws(p + 1); continue; }
        if (*p != '{') break;
        const char *end = json_skip_val(p);
        if (!end) break;
        size_t slen = (size_t)(end - p);
        char *step = malloc(slen + 1);
        if (!step) break;
        memcpy(step, p, slen); step[slen] = 0;
        char stype[48] = "";
        json_get_str(step, "type", stype, sizeof stype);
        if (strcmp(stype, "model_output") == 0) {
            const char *cont = skip_ws(json_obj_get(step, "content"));
            if (cont && *cont == '[') {
                const char *cp = skip_ws(cont + 1);
                while (cp && *cp && *cp != ']') {
                    if (*cp == ',') { cp = skip_ws(cp + 1); continue; }
                    if (*cp != '{') break;
                    const char *cend = json_skip_val(cp);
                    if (!cend) break;
                    size_t clen = (size_t)(cend - cp);
                    char *item = malloc(clen + 1);
                    if (item) {
                        memcpy(item, cp, clen); item[clen] = 0;
                        char itype[32] = "";
                        json_get_str(item, "type", itype, sizeof itype);
                        if (strcmp(itype, "text") == 0) {
                            const char *tv = json_obj_get(item, "text");
                            if (tv && *tv == '"') {
                                StrBuf part = {0};
                                if (json_parse_str(tv, &part) && part.data) {
                                    sb_adds(out, part.data);
                                    found = 1;
                                }
                                sb_free(&part);
                            }
                        }
                        free(item);
                    }
                    cp = skip_ws(cend);
                }
            }
        }
        free(step);
        p = skip_ws(end);
    }
    if (!found) {
        snprintf(errbuf, errlen, "no model_output text step returned");
        return -1;
    }
    return 0;
}

/*
 * Inspect Interactions response steps[] for the first function_call step.
 * Populates call_id, fn_name, and JSON string of arguments if found.
 * Returns 1 if a function_call exists, 0 if none, -1 on parse failure.
 */
static int gemini_extract_function_call(const char *resp, char *call_id, size_t cid_len,
                                        char *fn_name, size_t fn_len, StrBuf *args_json)
{
    const char *steps = skip_ws(json_obj_get(resp, "steps"));
    if (!steps || *steps != '[') return -1;
    const char *p = skip_ws(steps + 1);
    while (p && *p && *p != ']') {
        if (*p == ',') { p = skip_ws(p + 1); continue; }
        if (*p != '{') break;
        const char *end = json_skip_val(p);
        if (!end) break;
        size_t slen = (size_t)(end - p);
        char *step = malloc(slen + 1);
        if (!step) return -1;
        memcpy(step, p, slen); step[slen] = 0;
        char stype[48] = "";
        json_get_str(step, "type", stype, sizeof stype);
        if (strcmp(stype, "function_call") == 0) {
            json_get_str(step, "id", call_id, cid_len);
            json_get_str(step, "name", fn_name, fn_len);
            const char *av = skip_ws(json_obj_get(step, "arguments"));
            if (av) {
                const char *aend = json_skip_val(av);
                if (aend) sb_append(args_json, av, (size_t)(aend - av));
            }
            free(step);
            return 1;
        }
        free(step);
        p = skip_ws(end);
    }
    return 0;
}

/* ---- Configuration & Google Auth (API key or OAuth 2.0 PKCE + refresh) ---- */

typedef struct {
    char auth_mode[16];     /* "none", "api_key", "oauth" */
    char api_key[256];
    char client_id[256];
    char client_secret[256];
    char project_id[128];
    char access_token[2048];
    char refresh_token[1024];
    long long expires_at;
    char model[64];
    char voice_mode[16];    /* "auto" or "verbatim" */
    char capture_device[64];
} VoiceConfig;

static void cfg_defaults(VoiceConfig *c)
{
    memset(c, 0, sizeof *c);
    snprintf(c->auth_mode, sizeof c->auth_mode, "none");
    snprintf(c->model, sizeof c->model, "%s", DEFAULT_MODEL);
    snprintf(c->voice_mode, sizeof c->voice_mode, "auto");
}

static void cfg_load(VoiceConfig *c)
{
    cfg_defaults(c);
    char *raw = read_file_cap(g_cfg_path, 65536, NULL);
    if (!raw) return;
    json_get_str(raw, "auth_mode", c->auth_mode, sizeof c->auth_mode);
    json_get_str(raw, "api_key", c->api_key, sizeof c->api_key);
    json_get_str(raw, "client_id", c->client_id, sizeof c->client_id);
    json_get_str(raw, "client_secret", c->client_secret, sizeof c->client_secret);
    json_get_str(raw, "project_id", c->project_id, sizeof c->project_id);
    json_get_str(raw, "access_token", c->access_token, sizeof c->access_token);
    json_get_str(raw, "refresh_token", c->refresh_token, sizeof c->refresh_token);
    c->expires_at = json_get_i64(raw, "expires_at", 0);
    json_get_str(raw, "model", c->model, sizeof c->model);
    json_get_str(raw, "voice_mode", c->voice_mode, sizeof c->voice_mode);
    json_get_str(raw, "capture_device", c->capture_device, sizeof c->capture_device);
    free(raw);
    if (!c->model[0]) snprintf(c->model, sizeof c->model, "%s", DEFAULT_MODEL);
    if (!c->voice_mode[0]) snprintf(c->voice_mode, sizeof c->voice_mode, "auto");
    /* Refuse deprecated legacy models even if written manually into config. */
    if (strncmp(c->model, "gemini-2.", 9) == 0 || strncmp(c->model, "gemini-1.", 9) == 0)
        snprintf(c->model, sizeof c->model, "%s", DEFAULT_MODEL);
}

static int cfg_save(const VoiceConfig *c)
{
    mkdir("/data/iridium", 0755);
    mkdir(GEMINI_DIR, 0700);
    StrBuf sb = {0};
    sb_adds(&sb, "{\n  \"auth_mode\": "); sb_add_json_str(&sb, c->auth_mode);
    sb_adds(&sb, ",\n  \"api_key\": "); sb_add_json_str(&sb, c->api_key);
    sb_adds(&sb, ",\n  \"client_id\": "); sb_add_json_str(&sb, c->client_id);
    sb_adds(&sb, ",\n  \"client_secret\": "); sb_add_json_str(&sb, c->client_secret);
    sb_adds(&sb, ",\n  \"project_id\": "); sb_add_json_str(&sb, c->project_id);
    sb_adds(&sb, ",\n  \"access_token\": "); sb_add_json_str(&sb, c->access_token);
    sb_adds(&sb, ",\n  \"refresh_token\": "); sb_add_json_str(&sb, c->refresh_token);
    char num[48];
    snprintf(num, sizeof num, ",\n  \"expires_at\": %lld", c->expires_at);
    sb_adds(&sb, num);
    sb_adds(&sb, ",\n  \"model\": "); sb_add_json_str(&sb, c->model);
    sb_adds(&sb, ",\n  \"voice_mode\": "); sb_add_json_str(&sb, c->voice_mode);
    sb_adds(&sb, ",\n  \"capture_device\": "); sb_add_json_str(&sb, c->capture_device);
    sb_adds(&sb, "\n}\n");
    int rc = write_file_atomic(g_cfg_path, sb.data, sb.len, 0600);
    sb_free(&sb);
    return rc;
}

/* ---- URL encoding & curl HTTPS wrapper ---- */

static void url_encode(const char *s, StrBuf *out)
{
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            sb_append(out, (const char *)p, 1);
        } else {
            char e[4] = { '%', hex[*p >> 4], hex[*p & 15], 0 };
            sb_append(out, e, 3);
        }
    }
}

static void url_decode_inplace(char *s)
{
    char *dst = s;
    for (; *s; s++) {
        if (*s == '+') *dst++ = ' ';
        else if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            int hi = isdigit((unsigned char)s[1]) ? s[1] - '0' : tolower((unsigned char)s[1]) - 'a' + 10;
            int lo = isdigit((unsigned char)s[2]) ? s[2] - '0' : tolower((unsigned char)s[2]) - 'a' + 10;
            *dst++ = (char)((hi << 4) | lo);
            s += 2;
        } else {
            *dst++ = *s;
        }
    }
    *dst = '\0';
}

/* Run curl via fork/execvp writing HTTP status code on stdout (into out_body). */
static int run_curl(const char *const argv[], StrBuf *out_body, int *out_http_code)
{
    int pfd[2];
    if (pipe(pfd) < 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); if (devnull > 2) close(devnull); }
        close(pfd[1]);
        execv("/usr/bin/curl", (char *const *)argv);
        _exit(127);
    }
    close(pfd[1]);
    char buf[4096];
    ssize_t n;
    while ((n = read(pfd[0], buf, sizeof buf)) > 0)
        sb_append(out_body, buf, (size_t)n);
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (out_http_code) *out_http_code = 0;
    /* Expect curl -w "\n%{http_code}" suffix if caller used it. */
    if (out_http_code && out_body->data && out_body->len >= 4) {
        char *nl = strrchr(out_body->data, '\n');
        if (nl && strlen(nl + 1) == 3 && isdigit((unsigned char)nl[1])) {
            *out_http_code = atoi(nl + 1);
            *nl = '\0';
            out_body->len = (size_t)(nl - out_body->data);
        }
    }
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

/* Refresh OAuth access token if expired. Returns 0 when token is ready. */
static int ensure_oauth_fresh(VoiceConfig *c, char *err, size_t errlen)
{
    time_t now = time(NULL);
    if (c->access_token[0] && c->expires_at > (long long)now + 60)
        return 0;
    if (!c->refresh_token[0] || !c->client_id[0]) {
        snprintf(err, errlen, "OAuth token expired and no refresh_token stored");
        return -1;
    }
    StrBuf form = {0}, resp = {0};
    sb_adds(&form, "grant_type=refresh_token&client_id=");
    url_encode(c->client_id, &form);
    if (c->client_secret[0]) {
        sb_adds(&form, "&client_secret=");
        url_encode(c->client_secret, &form);
    }
    sb_adds(&form, "&refresh_token=");
    url_encode(c->refresh_token, &form);

    char timeout_s[16];
    snprintf(timeout_s, sizeof timeout_s, "%d", HTTP_TIMEOUT_S);
    const char *argv[] = {
        "curl", "-sS", "-m", timeout_s, "-w", "\n%{http_code}",
        "-X", "POST", "-H", "Content-Type: application/x-www-form-urlencoded",
        "-d", form.data, OAUTH_TOKEN_URL, NULL
    };
    int code = 0;
    int rc = run_curl(argv, &resp, &code);
    sb_free(&form);
    if (rc < 0 || code < 200 || code >= 300 || !resp.data) {
        snprintf(err, errlen, "OAuth token refresh failed (HTTP %d)", code);
        sb_free(&resp);
        return -1;
    }
    if (json_get_str(resp.data, "access_token", c->access_token, sizeof c->access_token) < 0) {
        snprintf(err, errlen, "OAuth refresh response missing access_token");
        sb_free(&resp);
        return -1;
    }
    long long exp_in = json_get_i64(resp.data, "expires_in", 3600);
    c->expires_at = (long long)time(NULL) + exp_in;
    cfg_save(c);
    sb_free(&resp);
    return 0;
}

/* Prepare curl auth headers for either env GEMINI_API_KEY, stored API key, or OAuth Bearer. */
static int build_auth_headers(VoiceConfig *c, char *h1, size_t h1len,
                              char *h2, size_t h2len, char *err, size_t errlen)
{
    h2[0] = '\0';
    const char *env_key = getenv("GEMINI_API_KEY");
    if (env_key && env_key[0]) {
        snprintf(h1, h1len, "x-goog-api-key: %s", env_key);
        return 0;
    }
    if (strcmp(c->auth_mode, "api_key") == 0 && c->api_key[0]) {
        snprintf(h1, h1len, "x-goog-api-key: %s", c->api_key);
        return 0;
    }
    if (strcmp(c->auth_mode, "oauth") == 0) {
        if (ensure_oauth_fresh(c, err, errlen) < 0) return -1;
        snprintf(h1, h1len, "Authorization: Bearer %s", c->access_token);
        if (c->project_id[0])
            snprintf(h2, h2len, "x-goog-user-project: %s", c->project_id);
        return 0;
    }
    snprintf(err, errlen, "Not connected to Google/Gemini yet (visit /setup or run iridium-ai setup)");
    return -1;
}

/* ---- Raw X11 active-window inspector (zero libX11 dependency) ---- */

typedef struct {
    int connected;
    uint32_t win;
    char wm_class[96];
    char wm_name[128];
    int is_terminal;
} FocusInfo;

static uint16_t xget16(const uint8_t *b) { return (uint16_t)(b[0] | (b[1] << 8)); }
static uint32_t xget32(const uint8_t *b) { return (uint32_t)(b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24)); }
static void xput16(uint8_t *b, uint16_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static void xput32(uint8_t *b, uint32_t v) { xput16(b, (uint16_t)v); xput16(b + 2, (uint16_t)(v >> 16)); }

static int xread_all(int fd, void *buf, size_t n)
{
    uint8_t *p = buf;
    while (n) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; }
        p += r; n -= (size_t)r;
    }
    return 0;
}

static int xwrite_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w <= 0) { if (w < 0 && errno == EINTR) continue; return -1; }
        p += w; n -= (size_t)w;
    }
    return 0;
}

/* Read X11 reply, discarding intervening events/errors; consumes extra length into opt. */
static int xread_reply(int fd, uint8_t rep[32], uint8_t **extra, size_t *extra_len)
{
    if (extra) *extra = NULL;
    if (extra_len) *extra_len = 0;
    for (;;) {
        if (xread_all(fd, rep, 32) < 0) return -1;
        if (rep[0] == 1) break;             /* Reply */
        if (rep[0] == 0) return -1;         /* Error */
    }
    uint32_t words = xget32(rep + 4);
    if (words > 0) {
        size_t bytes = (size_t)words * 4;
        if (bytes > 262144) return -1;
        uint8_t *eb = malloc(bytes + 1);
        if (!eb || xread_all(fd, eb, bytes) < 0) { free(eb); return -1; }
        eb[bytes] = 0;
        if (extra) *extra = eb; else free(eb);
        if (extra_len) *extra_len = bytes;
    }
    return 0;
}

static uint32_t x_intern_atom(int fd, const char *name)
{
    size_t n = strlen(name);
    size_t pad = (4 - (n % 4)) % 4;
    size_t req_len = 8 + n + pad;
    uint8_t *req = calloc(1, req_len);
    if (!req) return 0;
    req[0] = 16;                            /* InternAtom */
    req[1] = 0;                             /* only-if-exists = false */
    xput16(req + 2, (uint16_t)(req_len / 4));
    xput16(req + 4, (uint16_t)n);
    memcpy(req + 8, name, n);
    int ok = xwrite_all(fd, req, req_len) == 0;
    free(req);
    if (!ok) return 0;
    uint8_t rep[32];
    if (xread_reply(fd, rep, NULL, NULL) < 0) return 0;
    return xget32(rep + 8);
}

static int x_get_str_prop(int fd, uint32_t win, uint32_t atom, char *out, size_t len)
{
    if (!win || !atom) return -1;
    uint8_t req[24] = { 20, 0, 6, 0 };      /* GetProperty */
    xput32(req + 4, win);
    xput32(req + 8, atom);
    xput32(req + 12, 0);                    /* AnyPropertyType */
    xput32(req + 16, 0);
    xput32(req + 20, 64);                   /* max 256 bytes */
    if (xwrite_all(fd, req, sizeof req) < 0) return -1;
    uint8_t rep[32];
    uint8_t *extra = NULL;
    size_t elen = 0;
    if (xread_reply(fd, rep, &extra, &elen) < 0) return -1;
    uint32_t val_len = xget32(rep + 16);
    if (rep[1] != 8 || !extra || !val_len) { free(extra); return -1; }
    if (val_len > elen) val_len = (uint32_t)elen;
    /* WM_CLASS separates instance\0class\0: turn internal NUL into space for matching. */
    size_t copy = val_len < len - 1 ? val_len : len - 1;
    for (size_t i = 0; i < copy; i++)
        out[i] = extra[i] ? (char)extra[i] : ' ';
    out[copy] = '\0';
    while (copy && out[copy - 1] == ' ') out[--copy] = '\0';
    free(extra);
    return out[0] ? 0 : -1;
}

static uint32_t x_query_parent(int fd, uint32_t win)
{
    uint8_t req[8] = { 15, 0, 2, 0 };       /* QueryTree */
    xput32(req + 4, win);
    if (xwrite_all(fd, req, sizeof req) < 0) return 0;
    uint8_t rep[32];
    uint8_t *extra = NULL;
    if (xread_reply(fd, rep, &extra, NULL) < 0) return 0;
    free(extra);
    return xget32(rep + 12);
}

/* Case-insensitive substring check. */
static int str_contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return 0;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            i++;
        if (i == nl) return 1;
    }
    return 0;
}

static int classify_is_terminal(const char *wm_class, const char *wm_name)
{
    static const char *const terms[] = {
        "lxterminal", "xterm", "rxvt", "urxvt", "st-256color", "alacritty",
        "sakura", "kitty", "foot", "terminal"
    };
    for (size_t i = 0; i < sizeof terms / sizeof terms[0]; i++) {
        if (str_contains_ci(wm_class, terms[i]) || str_contains_ci(wm_name, terms[i]))
            return 1;
    }
    if (strstr(wm_name, "@y2linux:") || strstr(wm_name, "iridium@"))
        return 1;
    return 0;
}

/*
 * Open a connection to the X11 Unix socket and complete the core handshake.
 * Outputs the root window ID and keyboard keycode bounds when non-NULL.
 * Returns the connected socket fd on success, or -1 on error.
 */
static int x_connect(const char *sock_path, uint32_t *root_out,
                     uint8_t *min_kc_out, uint8_t *max_kc_out)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", sock_path);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { close(fd); return -1; }

    /* Little-endian ('l') X11 protocol 11.0 setup request with no auth. */
    uint8_t hdr[12] = { 'l', 0, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, rep[8];
    if (xwrite_all(fd, hdr, sizeof hdr) < 0 || xread_all(fd, rep, 8) < 0 || rep[0] != 1) {
        close(fd);
        return -1;
    }
    size_t setup_len = (size_t)xget16(rep + 6) * 4;
    uint8_t *setup = malloc(setup_len ? setup_len : 1);
    if (!setup || (setup_len && xread_all(fd, setup, setup_len) < 0) || setup_len < 36) {
        free(setup); close(fd); return -1;
    }
    int vlen = xget16(setup + 16), nfmt = setup[21];
    size_t scr_off = 32u + (size_t)((vlen + 3) & ~3) + 8u * (size_t)nfmt;
    if (scr_off + 4 > setup_len) {
        free(setup); close(fd); return -1;
    }
    if (root_out) *root_out = xget32(setup + scr_off);
    if (min_kc_out) *min_kc_out = setup[26];
    if (max_kc_out) *max_kc_out = setup[27];
    free(setup);
    return fd;
}

/* Connect to X11 Unix socket and query focused window WM_CLASS / title. */
static void x11_inspect_focus(const char *sock_path, FocusInfo *fi)
{
    memset(fi, 0, sizeof *fi);
    uint32_t root = 0;
    int fd = x_connect(sock_path, &root, NULL, NULL);
    if (fd < 0) return;
    fi->connected = 1;

    uint8_t rep[32];
    uint8_t gfocus[4] = { 43, 0, 1, 0 };    /* GetInputFocus */
    if (xwrite_all(fd, gfocus, sizeof gfocus) < 0 || xread_reply(fd, rep, NULL, NULL) < 0) {
        close(fd);
        return;
    }
    uint32_t w = xget32(rep + 8);
    fi->win = w;
    uint32_t a_wm_class = 67;               /* Predefined XA_WM_CLASS */
    uint32_t a_wm_name = 39;                /* Predefined XA_WM_NAME */
    uint32_t a_net_name = x_intern_atom(fd, "_NET_WM_NAME");

    /* Walk up window tree from focused subwindow to client top-level window. */
    for (int hop = 0; hop < 8 && w && w != root; hop++) {
        if (x_get_str_prop(fd, w, a_wm_class, fi->wm_class, sizeof fi->wm_class) == 0) {
            if (x_get_str_prop(fd, w, a_net_name, fi->wm_name, sizeof fi->wm_name) < 0)
                x_get_str_prop(fd, w, a_wm_name, fi->wm_name, sizeof fi->wm_name);
            fi->win = w;
            break;
        }
        if (!fi->wm_name[0]) {
            if (x_get_str_prop(fd, w, a_net_name, fi->wm_name, sizeof fi->wm_name) < 0)
                x_get_str_prop(fd, w, a_wm_name, fi->wm_name, sizeof fi->wm_name);
        }
        uint32_t parent = x_query_parent(fd, w);
        if (!parent || parent == root) break;
        w = parent;
    }
    fi->is_terminal = classify_is_terminal(fi->wm_class, fi->wm_name);
    close(fd);
}

/*
 * Emit a single X11 XTEST core keyboard event (KeyPress=2 or KeyRelease=3) for
 * the given keycode. XTEST works uniformly across both Xorg (mirror) and Xvfb
 * (remote headless server), unlike kernel uinput which Xvfb does not read.
 */
static int xtest_send_key(int fd, uint8_t xtest_major, uint8_t ev_type, uint8_t keycode)
{
    uint8_t ev[36];
    memset(ev, 0, sizeof ev);
    ev[0] = xtest_major;
    ev[1] = 2;                              /* X_XTestFakeInput minor opcode */
    xput16(ev + 2, 9);                      /* 9 x 32-bit words = 36 bytes */
    ev[4] = ev_type;                        /* 2 = KeyPress, 3 = KeyRelease */
    ev[5] = keycode;
    return xwrite_all(fd, ev, sizeof ev);
}

/*
 * Inject UTF-8/ASCII text (and optional Return) into the focused X11 client
 * using the XTEST extension over the X11 Unix socket. Returns 0 on success or
 * -1 if the X server or XTEST extension is unavailable.
 */
static int x11_inject_text(const char *sock_path, const char *text, int press_enter)
{
    if (!text) text = "";
    if (!text[0] && !press_enter) return 0;

    uint32_t root = 0;
    uint8_t min_kc = 0, max_kc = 0;
    int fd = x_connect(sock_path, &root, &min_kc, &max_kc);
    if (fd < 0) return -1;
    (void)root;
    if (max_kc < min_kc) { close(fd); return -1; }

    /* QueryExtension(98) for "XTEST" (length 5, padded to 8 bytes). */
    uint8_t qext[16] = {
        98, 0, 4, 0, 5, 0, 0, 0,
        'X', 'T', 'E', 'S', 'T', 0, 0, 0
    };
    uint8_t rep[32];
    if (xwrite_all(fd, qext, sizeof qext) < 0 || xread_reply(fd, rep, NULL, NULL) < 0 || rep[8] != 1) {
        close(fd);
        return -1;
    }
    uint8_t xtest_major = rep[9];

    /* GetKeyboardMapping(101) across [min_kc..max_kc]. */
    int nkc = (int)max_kc - (int)min_kc + 1;
    if (nkc > 248) nkc = 248;
    uint8_t gkmap[8] = { 101, 0, 2, 0, min_kc, (uint8_t)nkc, 0, 0 };
    uint8_t *extra = NULL;
    size_t elen = 0;
    if (xwrite_all(fd, gkmap, sizeof gkmap) < 0 || xread_reply(fd, rep, &extra, &elen) < 0) {
        free(extra);
        close(fd);
        return -1;
    }
    uint8_t syms_per_kc = rep[1];
    if (syms_per_kc == 0 || !extra || elen < 4) {
        free(extra);
        close(fd);
        return -1;
    }

    uint8_t ascii_kc[128] = {0}, ascii_shift[128] = {0};
    uint8_t shift_kc = 0, ret_kc = 0, tab_kc = 0;
    int max_entries = (int)(elen / ((size_t)syms_per_kc * 4u));
    if (max_entries < nkc) nkc = max_entries;

    for (int k = 0; k < nkc; k++) {
        uint8_t kc = (uint8_t)(min_kc + k);
        size_t base = (size_t)k * (size_t)syms_per_kc * 4u;
        uint32_t ks0 = xget32(extra + base);
        uint32_t ks1 = (syms_per_kc >= 2) ? xget32(extra + base + 4) : 0;

        if (!shift_kc && (ks0 == 0xffe1u || ks0 == 0xffe2u || ks1 == 0xffe1u || ks1 == 0xffe2u))
            shift_kc = kc;
        if (!ret_kc && (ks0 == 0xff0du || ks1 == 0xff0du))
            ret_kc = kc;
        if (!tab_kc && (ks0 == 0xff09u || ks1 == 0xff09u))
            tab_kc = kc;
        if (ks0 >= 0x20u && ks0 <= 0x7eu && !ascii_kc[ks0]) {
            ascii_kc[ks0] = kc;
            ascii_shift[ks0] = 0;
        }
        if (ks1 >= 0x20u && ks1 <= 0x7eu && !ascii_kc[ks1]) {
            ascii_kc[ks1] = kc;
            ascii_shift[ks1] = 1;
        }
    }
    free(extra);

    /* X11 implicitly shifts lowercase ASCII letters when column 1 omits them. */
    for (int c = 'A'; c <= 'Z'; c++) {
        if (!ascii_kc[c] && ascii_kc[c + 32]) {
            ascii_kc[c] = ascii_kc[c + 32];
            ascii_shift[c] = 1;
        }
    }

    int err = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        unsigned char c = *p;
        if (c == '\r' || c == '\n') {
            if (c == '\r' && p[1] == '\n') p++;
            if (ret_kc) {
                if (xtest_send_key(fd, xtest_major, 2, ret_kc) < 0 ||
                    xtest_send_key(fd, xtest_major, 3, ret_kc) < 0) { err = -1; break; }
                usleep(2000);
            }
            continue;
        }
        if (c == '\t') {
            if (tab_kc) {
                if (xtest_send_key(fd, xtest_major, 2, tab_kc) < 0 ||
                    xtest_send_key(fd, xtest_major, 3, tab_kc) < 0) { err = -1; break; }
                usleep(2000);
            }
            continue;
        }
        if (c >= 0x20 && c <= 0x7e && ascii_kc[c]) {
            uint8_t kc = ascii_kc[c];
            int sh = ascii_shift[c] && shift_kc;
            if (sh && xtest_send_key(fd, xtest_major, 2, shift_kc) < 0) { err = -1; break; }
            if (xtest_send_key(fd, xtest_major, 2, kc) < 0 ||
                xtest_send_key(fd, xtest_major, 3, kc) < 0) { err = -1; break; }
            if (sh && xtest_send_key(fd, xtest_major, 3, shift_kc) < 0) { err = -1; break; }
            usleep(2000);                       /* 2 ms pacing avoids dropped X events on slow MT6582 */
        }
    }

    if (!err && press_enter && ret_kc) {
        if (xtest_send_key(fd, xtest_major, 2, ret_kc) < 0 ||
            xtest_send_key(fd, xtest_major, 3, ret_kc) < 0)
            err = -1;
    }

    /* Flush queued XTEST requests via GetInputFocus(43) round-trip before close. */
    if (!err) {
        uint8_t gfocus[4] = { 43, 0, 1, 0 };
        if (xwrite_all(fd, gfocus, sizeof gfocus) < 0 || xread_reply(fd, rep, NULL, NULL) < 0)
            err = -1;
    }
    close(fd);
    return err;
}

/* ---- Local microphone discovery & HUD/typing IPC ---- */

/*
 * Probe /proc/asound/pcm for any real capture PCM, explicitly skipping the
 * MT6627 FM Capture dummy DAI on card 0 device 2 (no analog mic is wired there).
 * Returns 1 if a capture PCM like "plughw:1,0" was found, 0 otherwise.
 */
static int detect_capture_pcm(const VoiceConfig *cfg, char *dev, size_t len, char *label, size_t llen)
{
    if (cfg->capture_device[0]) {
        snprintf(dev, len, "%s", cfg->capture_device);
        snprintf(label, llen, "Configured (%s)", cfg->capture_device);
        return 1;
    }
    FILE *f = fopen("/proc/asound/pcm", "re");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (!strstr(line, "capture")) continue;
            if (strstr(line, "FM Capture") || strstr(line, "snd-soc-dummy-dai")) continue;
            int card = -1, pcm = -1;
            if (sscanf(line, "%d-%d:", &card, &pcm) == 2 && card >= 0 && pcm >= 0) {
                snprintf(dev, len, "plughw:%d,%d", card, pcm);
                char *c = strchr(line, ':');
                snprintf(label, llen, "%s", c ? c + 1 : dev);
                label[strcspn(label, "\r\n:")] = 0;
                fclose(f);
                return 1;
            }
        }
        fclose(f);
    }
    snprintf(dev, len, "companion_web");
    snprintf(label, llen, "Companion Web / USB-C / BT mic");
    return 0;
}

static void send_hud(const char *msg)
{
    int fd = open(HUD_FIFO, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        if (write(fd, msg, strlen(msg)) < 0) { /* pointer optional */ }
        if (write(fd, "\n", 1) < 0) { /* pointer optional */ }
        close(fd);
    }
}

static int inject_text_fifo(const char *text, int press_enter)
{
    int fd = open(TYPE_FIFO, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t len = strlen(text);
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, text + off, len - off);
        if (n < 0) {
            if (errno == EAGAIN) { usleep(5000); continue; }
            close(fd);
            return -1;
        }
        off += (size_t)n;
    }
    if (press_enter) {
        if (write(fd, "\n", 1) < 0) { close(fd); return -1; }
    }
    close(fd);
    return 0;
}

/* Inject text using X11 XTEST first (works in both Xvfb remote and Xorg mirror),
 * falling back to iridium-pointer's uinput type.fifo if the X socket is absent. */
static int inject_text(const char *text, int press_enter)
{
    if (x11_inject_text(g_xsock_path, text, press_enter) == 0)
        return 0;
    return inject_text_fifo(text, press_enter);
}

/* ---- Hard C-level safety guardrail for terminal commands ---- */

/* Case-insensitive substring check requiring start-of-command / delimiter boundary. */
static int has_cmd_token(const char *cmd, const char *tok)
{
    size_t tl = strlen(tok);
    for (const char *p = cmd; *p; p++) {
        if (p != cmd) {
            char prev = p[-1];
            if (isalnum((unsigned char)prev) || prev == '_' || prev == '-') continue;
        }
        size_t i = 0;
        while (i < tl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)tok[i]))
            i++;
        if (i == tl) return 1;
    }
    return 0;
}

/*
 * Return 1 if cmd matches any destructive storage/filesystem/power pattern.
 * When true, auto-Enter is unconditionally suppressed and needs_confirm forced.
 */
static int command_is_dangerous(const char *cmd)
{
    static const char *const toks[] = {
        "rm -rf", "rm -fr", "mkfs", "fdisk", "parted", "sfdisk",
        "dd ", "reboot", "poweroff", "halt", "chmod -R", "chown -R", "wipefs"
    };
    static const char *const paths[] = {
        "/dev/mmcblk", "/dev/mtd", "> /dev/sd", ":(){"
    };
    if (!cmd) return 0;
    for (size_t i = 0; i < sizeof toks / sizeof toks[0]; i++) {
        if (has_cmd_token(cmd, toks[i])) return 1;
    }
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        if (str_contains_ci(cmd, paths[i])) return 1;
    }
    return 0;
}

/* ---- Gemini Voice/AI Processing Engine ---- */

typedef struct {
    int ok;
    char transcript[512];
    char action[32];        /* type_verbatim | type_command | run_command | answer */
    char text[1024];
    int press_enter;
    int needs_confirm;
    int typed;
    char explanation[256];
    char error[256];
} VoiceOutcome;

/* Invoke Gemini Interactions API (Auto Mode or Verbatim Mode) on audio and/or prompt. */
static void process_with_gemini(VoiceConfig *cfg, const FocusInfo *fi,
                                const uint8_t *wav_bytes, size_t wav_len,
                                const char *text_prompt, int force_verbatim,
                                int inject_to_x11, VoiceOutcome *out)
{
    memset(out, 0, sizeof *out);
    char h1[2300], h2[256], err[256] = "";
    if (build_auth_headers(cfg, h1, sizeof h1, h2, sizeof h2, err, sizeof err) < 0) {
        snprintf(out->error, sizeof out->error, "%s", err);
        return;
    }
    int verbatim = force_verbatim || (strcmp(cfg->voice_mode, "verbatim") == 0 && !text_prompt);
    char timeout_s[16];
    snprintf(timeout_s, sizeof timeout_s, "%d", HTTP_TIMEOUT_S);

    if (verbatim && wav_bytes && wav_len > 44) {
        /* Verbatim path: upload WAV to Files API, transcribe with gemini-3.5-transcribe. */
        if (write_file_atomic(TMP_WAV_PATH, wav_bytes, wav_len, 0600) < 0) {
            snprintf(out->error, sizeof out->error, "failed to stage WAV for upload");
            return;
        }
        StrBuf up_resp = {0};
        const char *up_argv[18];
        int k = 0;
        up_argv[k++] = "curl"; up_argv[k++] = "-sS"; up_argv[k++] = "-m"; up_argv[k++] = timeout_s;
        up_argv[k++] = "-w"; up_argv[k++] = "\n%{http_code}";
        up_argv[k++] = "-X"; up_argv[k++] = "POST";
        up_argv[k++] = "-H"; up_argv[k++] = h1;
        if (h2[0]) { up_argv[k++] = "-H"; up_argv[k++] = h2; }
        up_argv[k++] = "-H"; up_argv[k++] = "Content-Type: audio/wav";
        up_argv[k++] = "--data-binary"; up_argv[k++] = "@" TMP_WAV_PATH;
        up_argv[k++] = FILES_UPLOAD_URL;
        up_argv[k] = NULL;
        int code = 0;
        run_curl(up_argv, &up_resp, &code);
        char furi[256] = "";
        if (up_resp.data) {
            const char *fobj = json_obj_get(up_resp.data, "file");
            if (fobj) json_get_str(fobj, "uri", furi, sizeof furi);
            if (!furi[0]) json_get_str(up_resp.data, "uri", furi, sizeof furi);
        }
        sb_free(&up_resp);
        if (code < 200 || code >= 300 || !furi[0]) {
            snprintf(out->error, sizeof out->error, "Files API upload failed (HTTP %d)", code);
            return;
        }
        StrBuf req = {0};
        sb_adds(&req, "{\"model\":\"models/" TRANSCRIBE_MODEL "\",\"store\":false,\"input\":[{\"type\":\"audio\",\"uri\":");
        sb_add_json_str(&req, furi);
        sb_adds(&req, ",\"mime_type\":\"audio/wav\"}],\"generation_config\":{\"transcription_config\":{\"mode\":{\"type\":\"smart\"}}}}");
        write_file_atomic(TMP_REQ_PATH, req.data, req.len, 0600);
        sb_free(&req);

        StrBuf tr_resp = {0};
        const char *tr_argv[18];
        k = 0;
        tr_argv[k++] = "curl"; tr_argv[k++] = "-sS"; tr_argv[k++] = "-m"; tr_argv[k++] = timeout_s;
        tr_argv[k++] = "-w"; tr_argv[k++] = "\n%{http_code}";
        tr_argv[k++] = "-X"; tr_argv[k++] = "POST";
        tr_argv[k++] = "-H"; tr_argv[k++] = h1;
        if (h2[0]) { tr_argv[k++] = "-H"; tr_argv[k++] = h2; }
        tr_argv[k++] = "-H"; tr_argv[k++] = "Content-Type: application/json";
        tr_argv[k++] = "-H"; tr_argv[k++] = API_REV_HDR;
        tr_argv[k++] = "-d"; tr_argv[k++] = "@" TMP_REQ_PATH;
        tr_argv[k++] = INTERACTIONS_URL;
        tr_argv[k] = NULL;
        run_curl(tr_argv, &tr_resp, &code);
        StrBuf txt = {0};
        if (tr_resp.data && gemini_extract_text(tr_resp.data, &txt, err, sizeof err) == 0) {
            out->ok = 1;
            snprintf(out->transcript, sizeof out->transcript, "%s", txt.data ? txt.data : "");
            snprintf(out->action, sizeof out->action, "type_verbatim");
            snprintf(out->text, sizeof out->text, "%s", txt.data ? txt.data : "");
            snprintf(out->explanation, sizeof out->explanation, "Transcribed with " TRANSCRIBE_MODEL);
            if (inject_to_x11 && out->text[0])
                out->typed = (inject_text(out->text, 0) == 0);
        } else {
            snprintf(out->error, sizeof out->error, "%s", err[0] ? err : "transcription failed");
        }
        sb_free(&txt);
        sb_free(&tr_resp);
        return;
    }

    /* Auto / Intelligent Mode: single Interactions call with structured JSON schema. */
    const char *sys_inst =
        "You are Iridium Voice, the lightweight AI keyboard & terminal assistant on an Innioasis Y2 "
        "(MT6582 ARMv7, Alpine 3.24 musl desktop chroot). Preinstalled tools: apk, node, npm, iridium-ai, "
        "iridium-desktop, iridium-switch, iridium-repair, pcmanfm, lxterminal, netsurf, rhythmbox. "
        "Strategy: "
        "1) When is_terminal=false (browser, search, editor), return action='type_verbatim' with clean "
        "dictated text unless explicitly asked for a command/question. "
        "2) When is_terminal=true (lxterminal/xterm), if the user states a goal like 'install firefox' "
        "or 'check disk space', formulate the exact safe Alpine/Iridium command (e.g. 'iridium-desktop install-firefox' "
        "or 'apk add <pkg>' or 'df -h') and return action='type_command' with press_enter=false so the user reviews it first; "
        "set press_enter=true and action='run_command' ONLY for strictly read-only inspection commands when the user says 'run ...'. "
        "3) If the user dictates literal shell flags/code, keep them verbatim. "
        "4) NEVER set press_enter=true for destructive commands (rm, dd, mkfs, fdisk, reboot); set needs_confirm=true.";

    StrBuf req = {0};
    sb_adds(&req, "{\"model\":");
    sb_add_json_str(&req, cfg->model[0] ? cfg->model : DEFAULT_MODEL);
    sb_adds(&req, ",\"store\":false,\"system_instruction\":");
    sb_add_json_str(&req, sys_inst);
    sb_adds(&req, ",\"input\":[{\"type\":\"text\",\"text\":");
    char ctx[512];
    snprintf(ctx, sizeof ctx, "Active X11 window: class=%s title=%s is_terminal=%s%s%s",
             fi->wm_class[0] ? fi->wm_class : "(none)",
             fi->wm_name[0] ? fi->wm_name : "(none)",
             fi->is_terminal ? "true" : "false",
             text_prompt ? "\nUser input: " : "",
             text_prompt ? text_prompt : "");
    sb_add_json_str(&req, ctx);
    sb_adds(&req, "}");
    if (wav_bytes && wav_len > 44) {
        sb_adds(&req, ",{\"type\":\"audio\",\"data\":\"");
        sb_add_b64(&req, wav_bytes, wav_len, 0);
        sb_adds(&req, "\",\"mime_type\":\"audio/wav\"}");
    }
    sb_adds(&req,
        "],\"response_format\":{\"type\":\"text\",\"mime_type\":\"application/json\",\"schema\":{"
        "\"type\":\"object\",\"properties\":{"
        "\"transcript\":{\"type\":\"string\"},"
        "\"action\":{\"type\":\"string\",\"enum\":[\"type_verbatim\",\"type_command\",\"run_command\",\"answer\"]},"
        "\"text\":{\"type\":\"string\"},"
        "\"press_enter\":{\"type\":\"boolean\"},"
        "\"needs_confirm\":{\"type\":\"boolean\"},"
        "\"explanation\":{\"type\":\"string\"}"
        "},\"required\":[\"transcript\",\"action\",\"text\",\"press_enter\",\"needs_confirm\",\"explanation\"]}}}");

    if (write_file_atomic(TMP_REQ_PATH, req.data, req.len, 0600) < 0) {
        sb_free(&req);
        snprintf(out->error, sizeof out->error, "failed to write request temp file");
        return;
    }
    sb_free(&req);

    StrBuf resp = {0};
    const char *argv[18];
    int k = 0;
    argv[k++] = "curl"; argv[k++] = "-sS"; argv[k++] = "-m"; argv[k++] = timeout_s;
    argv[k++] = "-w"; argv[k++] = "\n%{http_code}";
    argv[k++] = "-X"; argv[k++] = "POST";
    argv[k++] = "-H"; argv[k++] = h1;
    if (h2[0]) { argv[k++] = "-H"; argv[k++] = h2; }
    argv[k++] = "-H"; argv[k++] = "Content-Type: application/json";
    argv[k++] = "-H"; argv[k++] = API_REV_HDR;
    argv[k++] = "-d"; argv[k++] = "@" TMP_REQ_PATH;
    argv[k++] = INTERACTIONS_URL;
    argv[k] = NULL;

    int code = 0;
    run_curl(argv, &resp, &code);
    StrBuf model_json = {0};
    if (!resp.data || gemini_extract_text(resp.data, &model_json, err, sizeof err) < 0) {
        snprintf(out->error, sizeof out->error, "%s (HTTP %d)", err[0] ? err : "request failed", code);
        sb_free(&model_json);
        sb_free(&resp);
        return;
    }
    sb_free(&resp);

    json_get_str(model_json.data, "transcript", out->transcript, sizeof out->transcript);
    json_get_str(model_json.data, "action", out->action, sizeof out->action);
    json_get_str(model_json.data, "text", out->text, sizeof out->text);
    json_get_str(model_json.data, "explanation", out->explanation, sizeof out->explanation);
    out->press_enter = json_get_bool(model_json.data, "press_enter", 0);
    out->needs_confirm = json_get_bool(model_json.data, "needs_confirm", 0);
    sb_free(&model_json);

    /* Hard C-level safety guardrail: never auto-submit dangerous commands. */
    if (command_is_dangerous(out->text)) {
        out->press_enter = 0;
        out->needs_confirm = 1;
        if (strcmp(out->action, "run_command") == 0)
            snprintf(out->action, sizeof out->action, "type_command");
    }
    out->ok = 1;
    if (inject_to_x11 && out->text[0] && strcmp(out->action, "answer") != 0) {
        int enter = out->press_enter && !out->needs_confirm;
        out->typed = (inject_text(out->text, enter) == 0);
    }
}

/* ---- Local mic recording state (for Daemon + Toggle-to-Talk) ---- */

static struct {
    pid_t rec_pid;
    time_t rec_started;
    char pkce_verifier[96];
    VoiceOutcome last;
    char last_win[128];
} g_daemon;

static void stop_recording_and_process(VoiceConfig *cfg)
{
    if (g_daemon.rec_pid <= 0) return;
    kill(g_daemon.rec_pid, SIGINT);
    waitpid(g_daemon.rec_pid, NULL, 0);
    g_daemon.rec_pid = 0;
    send_hud("SHOW Gemini thinking...|Analyzing audio");

    size_t wlen = 0;
    uint8_t *wav = (uint8_t *)read_file_cap(TMP_WAV_PATH, MAX_HTTP_REQ, &wlen);
    FocusInfo fi;
    x11_inspect_focus(g_xsock_path, &fi);
    snprintf(g_daemon.last_win, sizeof g_daemon.last_win, "%.127s",
             fi.wm_class[0] ? fi.wm_class : fi.wm_name);
    if (!wav || wlen <= 44) {
        memset(&g_daemon.last, 0, sizeof g_daemon.last);
        snprintf(g_daemon.last.error, sizeof g_daemon.last.error, "No audio recorded");
        send_hud("SHOW Voice input|No audio recorded");
        free(wav);
        return;
    }
    process_with_gemini(cfg, &fi, wav, wlen, NULL, 0, 1, &g_daemon.last);
    free(wav);
    if (g_daemon.last.ok) {
        char hud[160];
        snprintf(hud, sizeof hud, "SHOW %s|%.110s",
                 strcmp(g_daemon.last.action, "type_command") == 0 ? "Staged command" :
                 strcmp(g_daemon.last.action, "run_command") == 0 ? "Ran command" :
                 strcmp(g_daemon.last.action, "answer") == 0 ? "Gemini answer" : "Typed text",
                 g_daemon.last.text[0] ? g_daemon.last.text : g_daemon.last.explanation);
        send_hud(hud);
    } else {
        char hud[160];
        snprintf(hud, sizeof hud, "SHOW Gemini error|%.120s", g_daemon.last.error);
        send_hud(hud);
    }
}

static void toggle_local_recording(VoiceConfig *cfg)
{
    if (g_daemon.rec_pid > 0) {
        stop_recording_and_process(cfg);
        return;
    }
    char dev[64], lbl[96];
    if (!detect_capture_pcm(cfg, dev, sizeof dev, lbl, sizeof lbl)) {
        send_hud("SHOW No local mic|Use Companion Web UI (:7420) or plug USB/BT mic");
        return;
    }
    unlink(TMP_WAV_PATH);
    pid_t pid = fork();
    if (pid == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); if (dn > 2) close(dn); }
        char sec[16];
        snprintf(sec, sizeof sec, "%d", MAX_REC_SECS);
        execl("/usr/bin/arecord", "arecord", "-q", "-D", dev, "-f", "S16_LE",
              "-r", "16000", "-c", "1", "-t", "wav", "-d", sec, TMP_WAV_PATH, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) {
        g_daemon.rec_pid = pid;
        g_daemon.rec_started = time(NULL);
        send_hud("SHOW Listening...|Select Voice input again to finish");
    }
}

/* ---- Companion Web UI (served at http://<y2-ip>:7420/) ---- */

static const char HTML_UI[] =
"<!doctype html><html lang=en><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
"<title>Iridium — Gemini Voice &amp; AI</title>"
"<style>"
":root{--bg:#f4f5f7;--surface:#ffffff;--bar:#e9ecf1;--rule:#d6d9de;--ink:#16181c;--soft:#5d636c;--accent:#1764dc;--accent-h:#1252b8;--ok-bg:#d7f2df;--ok-ink:#0f5132;--warn-bg:#fff3cd;--warn-ink:#664d03;--err-bg:#fde8e8;--err-ink:#842029;}"
"*{box-sizing:border-box;}"
"::selection{background:#4c95ff;color:#fff;}"
"body{font-family:system-ui,-apple-system,sans-serif;background:var(--bg);color:var(--ink);margin:0;padding:0;line-height:1.45;font-variant-numeric:tabular-nums;}"
"a{color:var(--accent);}"
":focus-visible{outline:2px solid var(--accent);outline-offset:2px;}"
".topbar{background:var(--bar);border-bottom:1px solid #9ea3aa;padding:12px 16px;}"
".wrap{max-width:720px;margin:0 auto;}"
".head-row{display:flex;justify-content:space-between;align-items:baseline;gap:12px;flex-wrap:wrap;}"
"h1{font-size:18px;font-weight:700;margin:0;letter-spacing:-0.01em;}"
".sub{font-size:13px;color:var(--soft);margin:4px 0 0;}"
".badges{display:flex;gap:8px;flex-wrap:wrap;margin-top:10px;}"
".pill{display:inline-flex;align-items:center;padding:3px 10px;border-radius:99px;font-size:12px;font-weight:600;background:#dfe3e9;color:var(--ink);}"
".ok{background:var(--ok-bg);color:var(--ok-ink);}.warn{background:var(--warn-bg);color:var(--warn-ink);}"
".shell{max-width:720px;margin:16px auto 32px;background:var(--surface);border:1px solid var(--rule);border-radius:8px;overflow:hidden;}"
".tabs{display:flex;border-bottom:1px solid var(--rule);background:#fafbfc;}"
".tab{flex:1;padding:11px 16px;border:0;background:transparent;font:inherit;font-size:14px;font-weight:600;color:var(--soft);cursor:pointer;border-bottom:2px solid transparent;border-radius:0;}"
".tab:hover{color:var(--ink);background:#f1f3f6;}"
".tab[aria-selected='true']{color:var(--accent);background:var(--surface);border-bottom-color:var(--accent);}"
".panel{padding:18px;}.panel[hidden]{display:none;}"
"h2{font-size:15px;font-weight:700;margin:0 0 8px;}"
".field{margin-bottom:14px;}"
"label{display:block;font-size:13px;font-weight:600;color:var(--ink);margin-bottom:4px;}"
".hint{font-size:12px;color:var(--soft);margin:4px 0 8px;}"
"input,select,textarea{width:100%;padding:8px 10px;border:1px solid #9ea3aa;border-radius:6px;font:inherit;font-size:14px;background:#fff;color:var(--ink);}"
"input:hover,select:hover,textarea:hover{border-color:#5d636c;}"
".row{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin:8px 0;}"
"button,.btn{background:var(--accent);color:#fff;border:1px solid transparent;border-radius:6px;padding:8px 14px;font:inherit;font-size:14px;font-weight:600;cursor:pointer;text-decoration:none;display:inline-flex;align-items:center;justify-content:center;}"
"button:hover,.btn:hover{background:var(--accent-h);}"
"button:disabled{opacity:0.55;cursor:not-allowed;}"
"button.sec,.btn.sec{background:#eef0f3;color:var(--ink);border-color:var(--rule);}"
"button.sec:hover,.btn.sec:hover{background:#e2e5ea;}"
"button.rec{background:#b42318;padding:12px 16px;width:100%;}"
"button.rec:hover{background:#912018;}"
"button.rec[aria-pressed='true']{background:#7a271a;}"
".notice{margin:12px 0 0;padding:10px 12px;border-radius:6px;font-size:13px;border:1px solid var(--rule);background:#fafbfc;}"
".notice.ok{background:var(--ok-bg);color:var(--ok-ink);border-color:#a3cfbb;}"
".notice.err{background:var(--err-bg);color:var(--err-ink);border-color:#f5c2c7;}"
".sep{border:0;border-top:1px solid var(--rule);margin:18px 0;}"
"pre,code{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;}"
"code{background:#eef0f3;padding:1px 5px;border-radius:4px;font-size:12px;}"
"pre{background:#0e1117;color:#e6edf3;padding:10px 12px;border-radius:6px;overflow:auto;font-size:12px;white-space:pre-wrap;margin:8px 0 0;}"
"</style></head><body>"
"<header class=topbar><div class=wrap>"
"<div class=head-row><h1>Iridium — Gemini Voice &amp; AI</h1><span id=modelBadge class=pill>gemini-4-hydrogen</span></div>"
"<p class=sub>Built on Y2Linux for Innioasis Y2. Connect Google once to enable voice dictation and terminal command assist.</p>"
"<div class=badges><span id=authBadge class=pill>Checking account...</span><span id=winBadge class=pill>Desktop idle</span><span id=micBadge class=pill>Mic: checking...</span></div>"
"</div></header>"
"<main class=shell>"
"<div class=tabs role=tablist aria-label='Companion views'>"
"<button id=tabSetup class=tab role=tab aria-selected='true' onclick=\"setTab('setup')\">Account Setup</button>"
"<button id=tabVoice class=tab role=tab aria-selected='false' onclick=\"setTab('voice')\">Voice &amp; Command</button>"
"</div>"
"<section id=panelSetup class=panel role=tabpanel>"
"<h2>Google AI Studio API Key</h2>"
"<p class=hint>Recommended on embedded Y2Linux. Keys stay in <code>/data/iridium/voice.json</code> (mode 0600).</p>"
"<div class=field><label for=apiKey>API Key</label>"
"<div class=row><input id=apiKey type=password placeholder='Paste AIza... API key' style='flex:1;min-width:220px'>"
"<a class='btn sec' target=_blank rel=noopener href='https://aistudio.google.com/apikey'>Get Key</a></div></div>"
"<div class=row><select id=model aria-label='Model' style='width:auto'>"
"<option value='gemini-4-hydrogen'>gemini-4-hydrogen (Smart Default)</option>"
"<option value='gemini-3.5-flash-lite'>gemini-3.5-flash-lite (Fastest)</option>"
"<option value='gemini-3.5-transcribe'>gemini-3.5-transcribe (Verbatim)</option></select>"
"<select id=vmode aria-label='Mode' style='width:auto'>"
"<option value='auto'>Auto (Verbatim + Terminal AI)</option>"
"<option value='verbatim'>Pure Verbatim Dictation</option></select>"
"<button id=saveKeyBtn onclick='saveKey()'>Save Key</button></div>"
"<hr class=sep>"
"<h2>Google OAuth 2.0 Sign-In (PKCE)</h2>"
"<p class=hint>Optional: sign in using a Desktop OAuth Client ID and Secret.</p>"
"<div class=field><label for=cid>OAuth Client ID</label><input id=cid placeholder='...apps.googleusercontent.com'></div>"
"<div class=field><label for=csec>OAuth Client Secret</label><input id=csec type=password placeholder='Client secret (optional for native PKCE)'></div>"
"<div class=field><label for=proj>Google Cloud Project ID (optional)</label><input id=proj placeholder='Used as x-goog-user-project if required'></div>"
"<div class=row><button class=sec onclick='startOAuth()'>Sign in with Google</button></div>"
"<div class=field style='margin-top:12px'><label for=manualCode>Callback URL or Authorization Code</label>"
"<div class=row><input id=manualCode placeholder='Paste full redirect URL or ?code= value' style='flex:1;min-width:220px'>"
"<button class=sec onclick='finishManualCode()'>Complete OAuth</button></div></div>"
"<div id=setupMsg class=notice style='display:none' role=status></div>"
"</section>"
"<section id=panelVoice class=panel role=tabpanel hidden>"
"<h2>Dictate or Send Command to Active Desktop Window</h2>"
"<div class=field><button id=pttBtn class=rec aria-pressed='false'>Record with Browser Mic</button>"
"<p class=hint>Browser microphone requires <code>localhost</code> (<code>ssh -L 7420:127.0.0.1:7420 root@&lt;ip&gt;</code>) or HTTPS. Over LAN HTTP, use Smart Input, WAV Upload, or a USB-C/BT mic.</p></div>"
"<div class=row><button class=sec onclick='triggerY2Mic()'>Toggle Y2 Local Mic</button>"
"<input type=file id=wavFile accept='audio/*,.wav' aria-label='Upload WAV audio' style='width:auto;padding:5px' onchange='uploadWav(this)'></div>"
"<div class=field style='margin-top:10px'><label for=askBox>Smart Text or Command Prompt</label>"
"<textarea id=askBox rows=2 placeholder='Dictate text, or ask e.g. \"install firefox\" when LXTerminal is focused...'></textarea>"
"<div class=row><button onclick='sendAsk(false)'>Smart Send</button>"
"<button class=sec onclick='sendAsk(true)'>Type Verbatim</button>"
"<button class=sec onclick='pressEnter()'>Send Enter</button></div></div>"
"<div id=outBox class=notice style='display:none' role=status><div id=outMeta class=hint style='margin:0'></div><pre id=outText></pre>"
"<div class=row><button id=confirmBtn style='display:none' onclick='confirmTyped()'>Confirm &amp; Press Enter</button></div></div>"
"</section></main>"
"<script>"
"let lastText='',ac=null,proc=null,pcm=[],tabInit=false;"
"function setTab(t){const s=t==='setup';document.getElementById('panelSetup').hidden=!s;document.getElementById('panelVoice').hidden=s;"
"document.getElementById('tabSetup').setAttribute('aria-selected',s);document.getElementById('tabVoice').setAttribute('aria-selected',!s);}"
"function showSetupMsg(txt,ok){const e=document.getElementById('setupMsg');e.style.display='block';e.className='notice '+(ok?'ok':'err');e.textContent=txt;}"
"async function refresh(){try{const r=await fetch('/api/status');const s=await r.json();"
"const ab=document.getElementById('authBadge');ab.textContent='Auth: '+s.auth_mode+(s.auth_ready?' (Ready)':' (Setup needed)');"
"ab.className='pill '+(s.auth_ready?'ok':'warn');"
"const wb=document.getElementById('winBadge');wb.textContent=s.x11_connected?('Window: '+(s.focused_window.window_class||s.focused_window.window_title||'Openbox')+(s.focused_window.is_terminal?' [TERM]':'')):'Desktop idle (setup ready)';"
"document.getElementById('micBadge').textContent='Mic: '+s.mic_source;"
"if(s.model){document.getElementById('model').value=s.model;document.getElementById('modelBadge').textContent=s.model;}"
"if(s.voice_mode)document.getElementById('vmode').value=s.voice_mode;"
"if(!tabInit){tabInit=true;if(location.pathname!=='/setup'&&s.auth_ready)setTab('voice');}}catch(e){}}"
"function showRes(d){const b=document.getElementById('outBox');b.style.display='block';b.className='notice '+(d.ok?'ok':'err');"
"document.getElementById('outMeta').textContent=d.ok?('Action: '+d.action+' | Typed: '+d.typed+(d.explanation?' | '+d.explanation:'')):('Error: '+d.error);"
"document.getElementById('outText').textContent=d.ok?(d.text||d.transcript):d.error;"
"lastText=d.text||'';document.getElementById('confirmBtn').style.display=(d.ok&&d.needs_confirm&&lastText)?'inline-flex':'none';}"
"async function sendAsk(verb){const q=document.getElementById('askBox').value.trim();if(!q)return;"
"const r=await fetch('/api/ask',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({prompt:q,verbatim:verb,inject:true})});showRes(await r.json());refresh();}"
"async function pressEnter(){await fetch('/api/type',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({text:'',enter:true})});}"
"async function confirmTyped(){await pressEnter();document.getElementById('confirmBtn').style.display='none';}"
"async function triggerY2Mic(){await fetch('/api/mic-toggle',{method:'POST'});refresh();}"
"async function saveKey(){const k=document.getElementById('apiKey').value.trim();if(!k){showSetupMsg('Paste an API key first.',false);return;}"
"const b=document.getElementById('saveKeyBtn');b.disabled=true;try{const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},"
"body:JSON.stringify({auth_mode:'api_key',api_key:k,model:document.getElementById('model').value,voice_mode:document.getElementById('vmode').value})});"
"const d=await r.json();showSetupMsg(d.ok?'API key saved to /data/iridium/voice.json!':('Error: '+(d.error||'failed')),!!d.ok);refresh();}finally{b.disabled=false;}}"
"async function startOAuth(){const r=await fetch('/api/oauth/start',{method:'POST',headers:{'Content-Type':'application/json'},"
"body:JSON.stringify({client_id:document.getElementById('cid').value.trim(),client_secret:document.getElementById('csec').value.trim(),project_id:document.getElementById('proj').value.trim(),origin:location.origin})});"
"const d=await r.json();if(d.auth_url)window.open(d.auth_url,'_blank','noopener');else showSetupMsg(d.error||'Failed to start OAuth',false);}"
"async function finishManualCode(){const v=document.getElementById('manualCode').value.trim();let code=v;try{const u=new URL(v);code=u.searchParams.get('code')||v;}catch(e){}"
"const r=await fetch('/oauth/callback?code='+encodeURIComponent(code)+'&json=1');const d=await r.json();showSetupMsg(d.ok?'Google OAuth connected!':('Error: '+(d.error||'failed')),!!d.ok);refresh();}"
"function encodeWav(samples,sr){const b=new ArrayBuffer(44+samples.length*2),v=new DataView(b);"
"const w=(o,s)=>{for(let i=0;i<s.length;i++)v.setUint8(o+i,s.charCodeAt(i));};"
"w(0,'RIFF');v.setUint32(4,36+samples.length*2,true);w(8,'WAVE');w(12,'fmt ');"
"v.setUint32(16,16,true);v.setUint16(20,1,true);v.setUint16(22,1,true);v.setUint32(24,sr,true);"
"v.setUint32(28,sr*2,true);v.setUint16(32,2,true);v.setUint16(34,16,true);w(36,'data');v.setUint32(40,samples.length*2,true);"
"let o=44;for(let i=0;i<samples.length;i++,o+=2){const s=Math.max(-1,Math.min(1,samples[i]));v.setInt16(o,s<0?s*0x8000:s*0x7fff,true);}return b;}"
"async function sendWavBlob(buf){const r=await fetch('/api/voice-audio',{method:'POST',headers:{'Content-Type':'audio/wav'},body:buf});showRes(await r.json());refresh();}"
"async function uploadWav(el){if(!el.files[0])return;await sendWavBlob(await el.files[0].arrayBuffer());}"
"const btn=document.getElementById('pttBtn');"
"btn.onclick=async()=>{if(ac){proc.disconnect();ac.close();ac=null;btn.setAttribute('aria-pressed','false');btn.textContent='Record with Browser Mic';"
"const flat=new Float32Array(pcm.reduce((a,b)=>a+b.length,0));let off=0;for(const c of pcm){flat.set(c,off);off+=c.length;}"
"await sendWavBlob(encodeWav(flat,16000));return;}"
"if(!navigator.mediaDevices||!navigator.mediaDevices.getUserMedia){showRes({ok:false,error:'Browser mic needs localhost (SSH tunnel) or HTTPS. Use Smart Text or WAV Upload.'});return;}"
"const st=await navigator.mediaDevices.getUserMedia({audio:true});ac=new(window.AudioContext||window.webkitAudioContext)({sampleRate:16000});"
"const src=ac.createMediaStreamSource(st);proc=ac.createScriptProcessor(4096,1,1);pcm=[];"
"proc.onaudioprocess=e=>pcm.push(new Float32Array(e.inputBuffer.getChannelData(0)));"
"src.connect(proc);proc.connect(ac.destination);btn.setAttribute('aria-pressed','true');btn.textContent='Recording... Click to Send';};"
"if(location.pathname==='/setup')setTab('setup');refresh();setInterval(refresh,5000);</script></body></html>";

/* ---- HTTP Server Helpers ---- */

static void http_send(int fd, const char *status, const char *ctype, const char *body, size_t len)
{
    char hdr[512];
    int n = snprintf(hdr, sizeof hdr,
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        status, ctype, len);
    xwrite_all(fd, hdr, (size_t)n);
    if (len) xwrite_all(fd, body, len);
}

static void outcome_to_json(const VoiceOutcome *o, StrBuf *sb)
{
    sb_adds(sb, "{\"ok\":"); sb_adds(sb, o->ok ? "true" : "false");
    sb_adds(sb, ",\"transcript\":"); sb_add_json_str(sb, o->transcript);
    sb_adds(sb, ",\"action\":"); sb_add_json_str(sb, o->action);
    sb_adds(sb, ",\"text\":"); sb_add_json_str(sb, o->text);
    sb_adds(sb, ",\"press_enter\":"); sb_adds(sb, o->press_enter ? "true" : "false");
    sb_adds(sb, ",\"needs_confirm\":"); sb_adds(sb, o->needs_confirm ? "true" : "false");
    sb_adds(sb, ",\"typed\":"); sb_adds(sb, o->typed ? "true" : "false");
    sb_adds(sb, ",\"explanation\":"); sb_add_json_str(sb, o->explanation);
    sb_adds(sb, ",\"error\":"); sb_add_json_str(sb, o->error);
    sb_adds(sb, "}\n");
}

static void status_to_json(VoiceConfig *cfg, StrBuf *sb)
{
    FocusInfo fi;
    x11_inspect_focus(g_xsock_path, &fi);
    char dev[64], lbl[96];
    int has_mic = detect_capture_pcm(cfg, dev, sizeof dev, lbl, sizeof lbl);
    const char *env_key = getenv("GEMINI_API_KEY");
    int auth_ready = (env_key && env_key[0]) ||
                     (strcmp(cfg->auth_mode, "api_key") == 0 && cfg->api_key[0]) ||
                     (strcmp(cfg->auth_mode, "oauth") == 0 && cfg->refresh_token[0]);
    sb_adds(sb, "{\"auth_mode\":");
    sb_add_json_str(sb, (env_key && env_key[0]) ? "env_api_key" : cfg->auth_mode);
    sb_adds(sb, ",\"auth_ready\":"); sb_adds(sb, auth_ready ? "true" : "false");
    sb_adds(sb, ",\"model\":"); sb_add_json_str(sb, cfg->model);
    sb_adds(sb, ",\"voice_mode\":"); sb_add_json_str(sb, cfg->voice_mode);
    sb_adds(sb, ",\"recording\":"); sb_adds(sb, g_daemon.rec_pid > 0 ? "true" : "false");
    sb_adds(sb, ",\"mic_ready\":"); sb_adds(sb, has_mic ? "true" : "false");
    sb_adds(sb, ",\"mic_source\":"); sb_add_json_str(sb, lbl);
    sb_adds(sb, ",\"x11_connected\":"); sb_adds(sb, fi.connected ? "true" : "false");
    sb_adds(sb, ",\"focused_window\":{\"window_class\":"); sb_add_json_str(sb, fi.wm_class);
    sb_adds(sb, ",\"window_title\":"); sb_add_json_str(sb, fi.wm_name);
    sb_adds(sb, ",\"is_terminal\":"); sb_adds(sb, fi.is_terminal ? "true" : "false");
    sb_adds(sb, "}}\n");
}

static void handle_http_client(int cfd, VoiceConfig *cfg)
{
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    StrBuf req = {0};
    char buf[4096];
    size_t hdr_end = 0, clen = 0;
    for (;;) {
        ssize_t n = read(cfd, buf, sizeof buf);
        if (n <= 0) break;
        if (req.len + (size_t)n > MAX_HTTP_REQ) { sb_free(&req); close(cfd); return; }
        sb_append(&req, buf, (size_t)n);
        if (!hdr_end && req.data) {
            char *sep = strstr(req.data, "\r\n\r\n");
            if (sep) {
                hdr_end = (size_t)(sep - req.data) + 4;
                const char *cl = strcasestr(req.data, "\nContent-Length:");
                if (cl && cl < sep) clen = (size_t)strtoul(cl + 16, NULL, 10);
                if (clen > MAX_HTTP_REQ - hdr_end) { sb_free(&req); close(cfd); return; }
            }
        }
        if (hdr_end && req.len >= hdr_end + clen) break;
    }
    if (!req.data || !hdr_end) { sb_free(&req); close(cfd); return; }

    char method[16] = "", path[512] = "";
    sscanf(req.data, "%15s %511s", method, path);
    char *qmark = strchr(path, '?');
    const char *query = qmark ? qmark + 1 : "";
    if (qmark) *qmark = '\0';
    const char *body = req.data + hdr_end;

    if (strcmp(method, "GET") == 0 && (strcmp(path, "/") == 0 || strcmp(path, "/setup") == 0)) {
        http_send(cfd, "200 OK", "text/html; charset=utf-8", HTML_UI, sizeof HTML_UI - 1);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/status") == 0) {
        StrBuf out = {0};
        status_to_json(cfg, &out);
        http_send(cfd, "200 OK", "application/json", out.data, out.len);
        sb_free(&out);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/config") == 0) {
        VoiceConfig nc = *cfg;
        char am[16] = "", ak[256] = "", md[64] = "", vm[16] = "";
        if (json_get_str(body, "auth_mode", am, sizeof am) == 0) snprintf(nc.auth_mode, sizeof nc.auth_mode, "%s", am);
        if (json_get_str(body, "api_key", ak, sizeof ak) == 0 && ak[0]) snprintf(nc.api_key, sizeof nc.api_key, "%s", ak);
        if (json_get_str(body, "model", md, sizeof md) == 0 && md[0]) snprintf(nc.model, sizeof nc.model, "%s", md);
        if (json_get_str(body, "voice_mode", vm, sizeof vm) == 0 && vm[0]) snprintf(nc.voice_mode, sizeof nc.voice_mode, "%s", vm);

        /* Verify credentials against /v1/models before reporting success. */
        char h1[2300], h2[256], err[256] = "";
        int ok = 0;
        if (build_auth_headers(&nc, h1, sizeof h1, h2, sizeof h2, err, sizeof err) == 0) {
            StrBuf mr = {0};
            const char *argv[] = { "curl", "-sS", "-m", "12", "-w", "\n%{http_code}",
                                   "-H", h1, h2[0] ? "-H" : MODELS_URL,
                                   h2[0] ? h2 : NULL, h2[0] ? MODELS_URL : NULL, NULL };
            int code = 0;
            run_curl(argv, &mr, &code);
            if (code >= 200 && code < 300) ok = 1;
            else snprintf(err, sizeof err, "Google rejected credential (HTTP %d)", code);
            sb_free(&mr);
        }
        if (ok) { *cfg = nc; cfg_save(cfg); }
        StrBuf out = {0};
        sb_adds(&out, "{\"ok\":"); sb_adds(&out, ok ? "true" : "false");
        sb_adds(&out, ",\"error\":"); sb_add_json_str(&out, err);
        sb_adds(&out, "}\n");
        http_send(cfd, ok ? "200 OK" : "400 Bad Request", "application/json", out.data, out.len);
        sb_free(&out);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/oauth/start") == 0) {
        char cid[256] = "", csec[256] = "", proj[128] = "", origin[128] = "http://127.0.0.1:7420";
        json_get_str(body, "client_id", cid, sizeof cid);
        json_get_str(body, "client_secret", csec, sizeof csec);
        json_get_str(body, "project_id", proj, sizeof proj);
        json_get_str(body, "origin", origin, sizeof origin);
        if (!cid[0]) {
            const char *errj = "{\"ok\":false,\"error\":\"client_id is required\"}\n";
            http_send(cfd, "400 Bad Request", "application/json", errj, strlen(errj));
        } else {
            snprintf(cfg->client_id, sizeof cfg->client_id, "%s", cid);
            if (csec[0]) snprintf(cfg->client_secret, sizeof cfg->client_secret, "%s", csec);
            snprintf(cfg->project_id, sizeof cfg->project_id, "%s", proj);
            cfg_save(cfg);

            uint8_t rnd[32];
            int ufd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
            if (ufd >= 0) {
                if (read(ufd, rnd, sizeof rnd) < 0) { /* deterministic fallback avoided below */ }
                close(ufd);
            }
            StrBuf ver = {0};
            sb_add_b64(&ver, rnd, sizeof rnd, 1);
            snprintf(g_daemon.pkce_verifier, sizeof g_daemon.pkce_verifier, "%s", ver.data);
            uint8_t dig[32];
            sha256_bytes((const uint8_t *)g_daemon.pkce_verifier, strlen(g_daemon.pkce_verifier), dig);
            StrBuf chg = {0};
            sb_add_b64(&chg, dig, sizeof dig, 1);

            /* Desktop OAuth clients redirect to http://127.0.0.1:<port>/oauth/callback. */
            StrBuf url = {0}, ruri = {0}, scopes = {0};
            sb_adds(&ruri, "http://127.0.0.1:7420/oauth/callback");
            url_encode(ruri.data, &scopes);
            StrBuf enc_scope = {0};
            url_encode(OAUTH_SCOPES, &enc_scope);
            sb_adds(&url, OAUTH_AUTH_URL "?response_type=code&access_type=offline&prompt=consent&client_id=");
            url_encode(cid, &url);
            sb_adds(&url, "&redirect_uri="); sb_adds(&url, scopes.data);
            sb_adds(&url, "&scope="); sb_adds(&url, enc_scope.data);
            sb_adds(&url, "&code_challenge_method=S256&code_challenge="); sb_adds(&url, chg.data);

            StrBuf out = {0};
            sb_adds(&out, "{\"ok\":true,\"auth_url\":"); sb_add_json_str(&out, url.data); sb_adds(&out, "}\n");
            http_send(cfd, "200 OK", "application/json", out.data, out.len);
            sb_free(&out); sb_free(&url); sb_free(&ruri); sb_free(&scopes); sb_free(&enc_scope);
            sb_free(&chg); sb_free(&ver);
        }
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/oauth/callback") == 0) {
        char code_val[512] = "";
        int want_json = strstr(query, "json=1") != NULL;
        const char *cp = strstr(query, "code=");
        if (cp) {
            cp += 5;
            size_t i = 0;
            while (cp[i] && cp[i] != '&' && i < sizeof code_val - 1) { code_val[i] = cp[i]; i++; }
            code_val[i] = '\0';
            url_decode_inplace(code_val);
        }
        char err[256] = "";
        int ok = 0;
        if (code_val[0] && cfg->client_id[0]) {
            StrBuf form = {0}, resp = {0};
            sb_adds(&form, "grant_type=authorization_code&client_id="); url_encode(cfg->client_id, &form);
            if (cfg->client_secret[0]) { sb_adds(&form, "&client_secret="); url_encode(cfg->client_secret, &form); }
            sb_adds(&form, "&code="); url_encode(code_val, &form);
            sb_adds(&form, "&redirect_uri="); url_encode("http://127.0.0.1:7420/oauth/callback", &form);
            if (g_daemon.pkce_verifier[0]) { sb_adds(&form, "&code_verifier="); url_encode(g_daemon.pkce_verifier, &form); }
            int hc = 0;
            const char *argv[] = {
                "curl", "-sS", "-m", "20", "-w", "\n%{http_code}",
                "-X", "POST", "-H", "Content-Type: application/x-www-form-urlencoded",
                "-d", form.data, OAUTH_TOKEN_URL, NULL
            };
            run_curl(argv, &resp, &hc);
            sb_free(&form);
            if (hc >= 200 && hc < 300 && resp.data &&
                json_get_str(resp.data, "access_token", cfg->access_token, sizeof cfg->access_token) == 0) {
                json_get_str(resp.data, "refresh_token", cfg->refresh_token, sizeof cfg->refresh_token);
                cfg->expires_at = (long long)time(NULL) + json_get_i64(resp.data, "expires_in", 3600);
                snprintf(cfg->auth_mode, sizeof cfg->auth_mode, "oauth");
                cfg_save(cfg);
                ok = 1;
            } else {
                snprintf(err, sizeof err, "OAuth code exchange failed (HTTP %d)", hc);
            }
            sb_free(&resp);
        } else {
            snprintf(err, sizeof err, "Missing code or OAuth client_id");
        }
        if (want_json) {
            StrBuf out = {0};
            sb_adds(&out, "{\"ok\":"); sb_adds(&out, ok ? "true" : "false");
            sb_adds(&out, ",\"error\":"); sb_add_json_str(&out, err); sb_adds(&out, "}\n");
            http_send(cfd, ok ? "200 OK" : "400 Bad Request", "application/json", out.data, out.len);
            sb_free(&out);
        } else {
            const char *html = ok ? "<html><body><h2>Connected to Google!</h2><p>You can close this tab and return to Iridium.</p></body></html>"
                                  : "<html><body><h2>OAuth Sign-In Failed</h2><p>Check your Client ID/Secret and code.</p></body></html>";
            http_send(cfd, ok ? "200 OK" : "400 Bad Request", "text/html", html, strlen(html));
        }
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/ask") == 0) {
        char prompt[1024] = "";
        json_get_str(body, "prompt", prompt, sizeof prompt);
        int verb = json_get_bool(body, "verbatim", 0);
        int inj = json_get_bool(body, "inject", 1);
        FocusInfo fi;
        x11_inspect_focus(g_xsock_path, &fi);
        if (json_get_bool(body, "terminal", 0)) fi.is_terminal = 1;
        VoiceOutcome o;
        if (verb && inj) {
            memset(&o, 0, sizeof o);
            o.ok = 1;
            snprintf(o.transcript, sizeof o.transcript, "%s", prompt);
            snprintf(o.action, sizeof o.action, "type_verbatim");
            snprintf(o.text, sizeof o.text, "%s", prompt);
            o.typed = (inject_text(prompt, 0) == 0);
        } else {
            process_with_gemini(cfg, &fi, NULL, 0, prompt, 0, inj, &o);
        }
        StrBuf out = {0};
        outcome_to_json(&o, &out);
        http_send(cfd, o.ok ? "200 OK" : "400 Bad Request", "application/json", out.data, out.len);
        sb_free(&out);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/voice-audio") == 0) {
        FocusInfo fi;
        x11_inspect_focus(g_xsock_path, &fi);
        VoiceOutcome o;
        send_hud("SHOW Gemini thinking...|Processing companion voice");
        process_with_gemini(cfg, &fi, (const uint8_t *)body, clen, NULL, 0, 1, &o);
        if (o.ok) send_hud("SHOW Voice input|Ready");
        else send_hud("SHOW Gemini error|See companion UI");
        StrBuf out = {0};
        outcome_to_json(&o, &out);
        http_send(cfd, o.ok ? "200 OK" : "400 Bad Request", "application/json", out.data, out.len);
        sb_free(&out);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/type") == 0) {
        char text[1024] = "";
        json_get_str(body, "text", text, sizeof text);
        int enter = json_get_bool(body, "enter", 0);
        int ok = (inject_text(text, enter) == 0);
        const char *res = ok ? "{\"ok\":true}\n" : "{\"ok\":false,\"error\":\"X11 XTEST and type.fifo unavailable\"}\n";
        http_send(cfd, ok ? "200 OK" : "503 Service Unavailable", "application/json", res, strlen(res));
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/mic-toggle") == 0) {
        toggle_local_recording(cfg);
        const char *res = "{\"ok\":true}\n";
        http_send(cfd, "200 OK", "application/json", res, strlen(res));
    } else {
        http_send(cfd, "404 Not Found", "text/plain", "Not found\n", 10);
    }
    sb_free(&req);
    close(cfd);
}

/* ---- Interactive Terminal Agent (stateful Interactions API with run_shell) ---- */

static __attribute__((unused)) int run_terminal_agent(VoiceConfig *cfg, const char *task)
{
    char h1[2300], h2[256], err[256] = "";
    if (build_auth_headers(cfg, h1, sizeof h1, h2, sizeof h2, err, sizeof err) < 0) {
        fprintf(stderr, "iridium-voice: %s\n", err);
        return 1;
    }
    char prev_id[256] = "";
    StrBuf next_input = {0};
    sb_add_json_str(&next_input, task);

    for (int turn = 0; turn < 12; turn++) {
        StrBuf req = {0};
        sb_adds(&req, "{\"model\":"); sb_add_json_str(&req, cfg->model[0] ? cfg->model : DEFAULT_MODEL);
        sb_adds(&req, ",\"store\":true");
        if (prev_id[0]) {
            sb_adds(&req, ",\"previous_interaction_id\":");
            sb_add_json_str(&req, prev_id);
        } else {
            sb_adds(&req, ",\"system_instruction\":\"You are the Iridium Y2 terminal assistant running on Alpine ARMv7 Linux. Use run_shell step-by-step to inspect or safely complete the user task.\"");
            sb_adds(&req, ",\"tools\":[{\"type\":\"function\",\"name\":\"run_shell\","
                    "\"description\":\"Run a shell command in the current terminal environment and return stdout/stderr/exit_code.\","
                    "\"parameters\":{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\"},\"reason\":{\"type\":\"string\"}},\"required\":[\"command\",\"reason\"]}}]");
        }
        sb_adds(&req, ",\"input\":"); sb_adds(&req, next_input.data); sb_adds(&req, "}");
        sb_free(&next_input);
        write_file_atomic(TMP_REQ_PATH, req.data, req.len, 0600);
        sb_free(&req);

        StrBuf resp = {0};
        const char *argv[18];
        int k = 0;
        argv[k++] = "curl"; argv[k++] = "-sS"; argv[k++] = "-m"; argv[k++] = "30";
        argv[k++] = "-w"; argv[k++] = "\n%{http_code}";
        argv[k++] = "-X"; argv[k++] = "POST";
        argv[k++] = "-H"; argv[k++] = h1;
        if (h2[0]) { argv[k++] = "-H"; argv[k++] = h2; }
        argv[k++] = "-H"; argv[k++] = "Content-Type: application/json";
        argv[k++] = "-H"; argv[k++] = API_REV_HDR;
        argv[k++] = "-d"; argv[k++] = "@" TMP_REQ_PATH;
        argv[k++] = INTERACTIONS_URL;
        argv[k] = NULL;
        int hc = 0;
        run_curl(argv, &resp, &hc);
        if (!resp.data || hc < 200 || hc >= 300) {
            fprintf(stderr, "iridium-voice: API error (HTTP %d): %s\n", hc, resp.data ? resp.data : "");
            sb_free(&resp);
            return 1;
        }
        json_get_str(resp.data, "id", prev_id, sizeof prev_id);

        char call_id[128] = "", fn_name[64] = "";
        StrBuf args_json = {0};
        int has_fc = gemini_extract_function_call(resp.data, call_id, sizeof call_id,
                                                  fn_name, sizeof fn_name, &args_json);
        if (has_fc == 1 && strcmp(fn_name, "run_shell") == 0) {
            char cmd[512] = "", reason[256] = "";
            json_get_str(args_json.data, "command", cmd, sizeof cmd);
            json_get_str(args_json.data, "reason", reason, sizeof reason);
            sb_free(&args_json);
            sb_free(&resp);

            printf("\n[Gemini proposes command] %s\n  Command: %s\n", reason, cmd);
            if (command_is_dangerous(cmd))
                printf("  WARNING: potentially destructive command!\n");
            printf("Execute? [y/N]: ");
            fflush(stdout);
            char ans[16] = "";
            if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) {
                sb_adds(&next_input, "[{\"type\":\"function_result\",\"name\":\"run_shell\",\"call_id\":");
                sb_add_json_str(&next_input, call_id);
                sb_adds(&next_input, ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"User declined to run this command.\"}]}}]");
                continue;
            }
            FILE *fp = popen(cmd, "r");
            StrBuf cmd_out = {0};
            if (fp) {
                char line[512];
                while (fgets(line, sizeof line, fp) && cmd_out.len < 8192)
                    sb_adds(&cmd_out, line);
                int status = pclose(fp);
                char tail[64];
                snprintf(tail, sizeof tail, "\n[exit_code=%d]", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
                sb_adds(&cmd_out, tail);
            } else {
                sb_adds(&cmd_out, "Failed to invoke shell");
            }
            printf("%s\n", cmd_out.data ? cmd_out.data : "");
            sb_adds(&next_input, "[{\"type\":\"function_result\",\"name\":\"run_shell\",\"call_id\":");
            sb_add_json_str(&next_input, call_id);
            sb_adds(&next_input, ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":");
            sb_add_json_str(&next_input, cmd_out.data ? cmd_out.data : "");
            sb_adds(&next_input, "}]}}]");
            sb_free(&cmd_out);
            continue;
        }
        sb_free(&args_json);

        StrBuf txt = {0};
        if (gemini_extract_text(resp.data, &txt, err, sizeof err) == 0)
            printf("\n%s\n", txt.data);
        else
            fprintf(stderr, "iridium-voice: %s\n", err);
        sb_free(&txt);
        sb_free(&resp);
        return 0;
    }
    fprintf(stderr, "iridium-voice: reached maximum agent turns\n");
    return 1;
}

/* ---- Daemon loop & CLI entry point ---- */

static __attribute__((unused)) int run_daemon(int port)
{
    VoiceConfig cfg;
    cfg_load(&cfg);
    mkdir(RUN_DIR, 0755);
    mkfifo(VOICE_CMD_FIFO, 0660);
    chmod(VOICE_CMD_FIFO, 0660);
    int cmd_fd = open(VOICE_CMD_FIFO, O_RDWR | O_NONBLOCK | O_CLOEXEC);

    int sfd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sfd < 0) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in sin = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons((uint16_t)port)
    };
    if (bind(sfd, (struct sockaddr *)&sin, sizeof sin) < 0 || listen(sfd, 8) < 0) {
        perror("bind/listen");
        close(sfd);
        return 1;
    }

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN);

    while (!g_quit) {
        if (g_daemon.rec_pid > 0) {
            int st = 0;
            if (waitpid(g_daemon.rec_pid, &st, WNOHANG) == g_daemon.rec_pid ||
                time(NULL) - g_daemon.rec_started > MAX_REC_SECS + 2) {
                stop_recording_and_process(&cfg);
            }
        }
        struct pollfd p[2] = {
            { .fd = sfd, .events = POLLIN },
            { .fd = cmd_fd, .events = POLLIN }
        };
        if (poll(p, cmd_fd >= 0 ? 2 : 1, 250) < 0 && errno != EINTR) break;
        if (cmd_fd >= 0 && (p[1].revents & POLLIN)) {
            char cbuf[64];
            ssize_t n = read(cmd_fd, cbuf, sizeof cbuf - 1);
            if (n > 0) {
                cbuf[n] = 0;
                if (strstr(cbuf, "toggle")) {
                    cfg_load(&cfg);
                    toggle_local_recording(&cfg);
                }
            }
        }
        if (p[0].revents & POLLIN) {
            int cfd = accept(sfd, NULL, NULL);
            if (cfd >= 0) {
                cfg_load(&cfg);
                handle_http_client(cfd, &cfg);
            }
        }
    }
    if (g_daemon.rec_pid > 0) { kill(g_daemon.rec_pid, SIGTERM); waitpid(g_daemon.rec_pid, NULL, 0); }
    if (cmd_fd >= 0) close(cmd_fd);
    close(sfd);
    return 0;
}

#ifdef IRIDIUM_VOICE_HOST_TEST
#include <assert.h>
int main(void)
{
    /* Test JSON extraction across current May 2026 Interactions steps[] schema. */
    const char *sample =
        "{\"id\":\"v1_abc\",\"status\":\"completed\",\"steps\":["
        "{\"type\":\"thought\",\"signature\":\"sig\",\"summary\":[{\"type\":\"text\",\"text\":\"thinking\"}]},"
        "{\"type\":\"model_output\",\"content\":[{\"type\":\"text\",\"text\":\"{\\\"transcript\\\":\\\"install firefox\\\",\\\"action\\\":\\\"type_command\\\",\\\"text\\\":\\\"iridium-desktop install-firefox\\\",\\\"press_enter\\\":false,\\\"needs_confirm\\\":false,\\\"explanation\\\":\\\"Install Firefox onto SD apps volume\\\"}\"}]}"
        "]}";
    StrBuf out = {0};
    char err[128] = "";
    assert(gemini_extract_text(sample, &out, err, sizeof err) == 0);
    char act[32] = "", txt[128] = "";
    assert(json_get_str(out.data, "action", act, sizeof act) == 0);
    assert(strcmp(act, "type_command") == 0);
    assert(json_get_str(out.data, "text", txt, sizeof txt) == 0);
    assert(strcmp(txt, "iridium-desktop install-firefox") == 0);
    sb_free(&out);

    /* Test function_call extraction and hard safety guardrails. */
    const char *fc = "{\"id\":\"v1_fc\",\"status\":\"requires_action\",\"steps\":[{\"type\":\"function_call\",\"id\":\"c1\",\"name\":\"run_shell\",\"arguments\":{\"command\":\"df -h\",\"reason\":\"check\"}}]}";
    char cid[32] = "", fn[32] = "";
    StrBuf args = {0};
    assert(gemini_extract_function_call(fc, cid, sizeof cid, fn, sizeof fn, &args) == 1);
    assert(strcmp(cid, "c1") == 0 && strcmp(fn, "run_shell") == 0);
    sb_free(&args);

    assert(command_is_dangerous("rm -rf /data") == 1);
    assert(command_is_dangerous("dd if=/dev/zero of=/dev/mmcblk0") == 1);
    assert(command_is_dangerous("apk add nodejs npm") == 0);
    assert(classify_is_terminal("lxterminal LXTerminal", "iridium@y2linux") == 1);
    assert(classify_is_terminal("NetSurf", "NetSurf") == 0);

    /* Test PKCE SHA-256 + base64url. */
    uint8_t dig[32];
    sha256_bytes((const uint8_t *)"abc", 3, dig);
    assert(dig[0] == 0xba && dig[1] == 0x78 && dig[2] == 0x16 && dig[3] == 0xbf);
    printf("iridium-voice host tests passed OK\n");
    return 0;
}
#else
int main(int argc, char **argv)
{
    int port = DEFAULT_PORT;
    const char *cmd = argc >= 2 ? argv[1] : "status";
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if ((!strcmp(argv[i], "--x-socket") || !strcmp(argv[i], "--x11")) && i + 1 < argc) g_xsock_path = argv[++i];
        else if (!strcmp(argv[i], "--config") && i + 1 < argc) g_cfg_path = argv[++i];
    }

    if (strcmp(cmd, "daemon") == 0) {
        return run_daemon(port);
    } else if (strcmp(cmd, "status") == 0) {
        VoiceConfig cfg; cfg_load(&cfg);
        StrBuf out = {0}; status_to_json(&cfg, &out);
        printf("%s", out.data);
        sb_free(&out);
        return 0;
    } else if (strcmp(cmd, "focus") == 0) {
        FocusInfo fi; x11_inspect_focus(g_xsock_path, &fi);
        printf("connected=%d class=%s title=%s is_terminal=%d\n",
               fi.connected, fi.wm_class, fi.wm_name, fi.is_terminal);
        return 0;
    } else if (strcmp(cmd, "test-auth") == 0) {
        VoiceConfig cfg; cfg_load(&cfg);
        char h1[2300], h2[256], err[256] = "";
        if (build_auth_headers(&cfg, h1, sizeof h1, h2, sizeof h2, err, sizeof err) < 0) {
            fprintf(stderr, "%s\n", err);
            return 1;
        }
        StrBuf mr = {0};
        const char *av[] = { "curl", "-sS", "-m", "12", "-w", "\n%{http_code}",
                             "-H", h1, h2[0] ? "-H" : MODELS_URL,
                             h2[0] ? h2 : NULL, h2[0] ? MODELS_URL : NULL, NULL };
        int code = 0; run_curl(av, &mr, &code);
        printf("HTTP %d\n", code);
        sb_free(&mr);
        return (code >= 200 && code < 300) ? 0 : 1;
    } else if (strcmp(cmd, "ask") == 0 && argc >= 3) {
        VoiceConfig cfg; cfg_load(&cfg);
        FocusInfo fi; x11_inspect_focus(g_xsock_path, &fi);
        int no_inject = 0;
        const char *prompt = NULL;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--no-inject")) no_inject = 1;
            else if (!strcmp(argv[i], "--x-socket") || !strcmp(argv[i], "--config")) i++;
            else if (!prompt) prompt = argv[i];
        }
        if (!prompt) return 2;
        VoiceOutcome o;
        process_with_gemini(&cfg, &fi, NULL, 0, prompt, 0, !no_inject, &o);
        StrBuf out = {0}; outcome_to_json(&o, &out);
        printf("%s", out.data);
        sb_free(&out);
        return o.ok ? 0 : 1;
    } else if (strcmp(cmd, "dictate") == 0) {
        VoiceConfig cfg; cfg_load(&cfg);
        const char *wav_path = NULL;
        int verb = 0, secs = 8, no_inject = 0;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--verbatim")) verb = 1;
            else if (!strcmp(argv[i], "--no-inject")) no_inject = 1;
            else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) secs = atoi(argv[++i]);
            else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav_path = argv[++i];
        }
        if (!wav_path) {
            char dev[64], lbl[96];
            if (!detect_capture_pcm(&cfg, dev, sizeof dev, lbl, sizeof lbl)) {
                fprintf(stderr, "iridium-voice: no local mic capture PCM found (use --wav or companion UI :7420)\n");
                return 1;
            }
            char sarg[16]; snprintf(sarg, sizeof sarg, "%d", secs > 0 && secs <= 30 ? secs : 8);
            pid_t pid = fork();
            if (pid == 0) {
                execl("/usr/bin/arecord", "arecord", "-q", "-D", dev, "-f", "S16_LE",
                      "-r", "16000", "-c", "1", "-t", "wav", "-d", sarg, TMP_WAV_PATH, (char *)NULL);
                _exit(127);
            }
            waitpid(pid, NULL, 0);
            wav_path = TMP_WAV_PATH;
        }
        size_t wlen = 0;
        uint8_t *wav = (uint8_t *)read_file_cap(wav_path, MAX_HTTP_REQ, &wlen);
        if (!wav || wlen <= 44) { fprintf(stderr, "iridium-voice: invalid wav %s\n", wav_path); free(wav); return 1; }
        FocusInfo fi; x11_inspect_focus(g_xsock_path, &fi);
        VoiceOutcome o;
        process_with_gemini(&cfg, &fi, wav, wlen, NULL, verb, !no_inject, &o);
        free(wav);
        StrBuf out = {0}; outcome_to_json(&o, &out);
        printf("%s", out.data);
        sb_free(&out);
        return o.ok ? 0 : 1;
    } else if (strcmp(cmd, "terminal-agent") == 0 && argc >= 3) {
        VoiceConfig cfg; cfg_load(&cfg);
        return run_terminal_agent(&cfg, argv[2]);
    }
    fprintf(stderr, "usage: iridium-voice daemon|status|focus|test-auth|ask|dictate|terminal-agent\n");
    return 2;
}
#endif
