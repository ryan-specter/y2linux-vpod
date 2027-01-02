/* Portable vPod Play metadata reader (see vpod_play.h). */
#include "vpod_play.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *read_file(const char *path, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > 8 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    unsigned char *buf = (unsigned char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = 0;
    if (out_len) *out_len = got;
    return buf;
}

int vpod_play_file_ok(const char *path)
{
    if (!path || !*path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long n = ftell(f);
    fclose(f);
    return n > 0;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static void xml_decode(char *dst, size_t cap, const char *src)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; ) {
        if (src[i] == '&') {
            if (!strncmp(src + i, "&amp;", 5)) { dst[j++] = '&'; i += 5; continue; }
            if (!strncmp(src + i, "&lt;", 4))  { dst[j++] = '<'; i += 4; continue; }
            if (!strncmp(src + i, "&gt;", 4))  { dst[j++] = '>'; i += 4; continue; }
            if (!strncmp(src + i, "&quot;", 6)){ dst[j++] = '"'; i += 6; continue; }
            if (!strncmp(src + i, "&apos;", 6)){ dst[j++] = '\''; i += 6; continue; }
        }
        dst[j++] = src[i++];
    }
    dst[j] = 0;
}

/* Value of the first <key>KEY</key> followed by <string>VALUE</string>. */
static int plist_string(const char *xml, const char *key, char *out, size_t cap)
{
    char needle[96];
    snprintf(needle, sizeof needle, "<key>%s</key>", key);
    const char *p = strstr(xml, needle);
    if (!p) return 0;
    p = strstr(p + strlen(needle), "<string>");
    if (!p) return 0;
    p += 8;
    const char *e = strstr(p, "</string>");
    if (!e) return 0;
    size_t n = (size_t)(e - p);
    if (n >= cap) n = cap - 1;
    char raw[512];
    if (n >= sizeof raw) n = sizeof raw - 1;
    memcpy(raw, p, n);
    raw[n] = 0;
    xml_decode(out, cap, raw);
    return out[0] != 0;
}

static unsigned be32(const unsigned char *p)
{
    return ((unsigned) p[0] << 24) | ((unsigned) p[1] << 16) |
           ((unsigned) p[2] << 8) | (unsigned) p[3];
}

static void get_meta_field(const unsigned char *key, const unsigned char *val, size_t len,
                           VpodPlayGame *game, int *got_name, int *got_dev, int *got_desc)
{
    char tmp[384];
    if (len >= sizeof tmp) len = sizeof tmp - 1;
    memcpy(tmp, val, len);
    tmp[len] = 0;
    if (!memcmp(key, "\xa9" "nam", 4)) {
        if (tmp[0] && !*got_name) { copy_str(game->name, sizeof game->name, tmp); *got_name = 1; }
    } else if (!memcmp(key, "aART", 4) || !memcmp(key, "\xa9" "ART", 4)) {
        if (tmp[0] && !*got_dev) { copy_str(game->developer, sizeof game->developer, tmp); *got_dev = 1; }
    } else if (!memcmp(key, "\xa9" "day", 4)) {
        if (tmp[0]) {
            char *dash = strchr(tmp, 'T');
            if (dash) *dash = 0;
            copy_str(game->released, sizeof game->released, tmp);
        }
    } else if (!memcmp(key, "\xa9" "cmt", 4) || !memcmp(key, "desc", 4) || !memcmp(key, "\xa9" "gen", 4)) {
        if (tmp[0] && !*got_desc && !strchr(tmp, '\n')) {
            copy_str(game->description, sizeof game->description, tmp);
            *got_desc = 1;
        }
    }
}

/* Walk MP4 atoms in [start, end). Handles meta/ilst/key/data nesting used by
 * the iTunesMetaData file shipped inside click-wheel game bundles. */
static void parse_meta_atoms(const unsigned char *data, size_t start, size_t end,
                             const unsigned char *key, VpodPlayGame *game,
                             int *got_name, int *got_dev, int *got_desc)
{
    size_t pos = start;
    while (pos + 8 <= end) {
        size_t size = be32(data + pos);
        if (size < 8 || pos + size > end) break;
        const unsigned char *type = data + pos + 4;
        size_t body = pos + 8, body_end = pos + size;
        if (!memcmp(type, "meta", 4) && body + 4 <= body_end) {
            parse_meta_atoms(data, body + 4, body_end, key, game, got_name, got_dev, got_desc);
        } else if (!memcmp(type, "ilst", 4)) {
            parse_meta_atoms(data, body, body_end, key, game, got_name, got_dev, got_desc);
        } else if (!memcmp(type, "data", 4)) {
            if (key && body + 8 <= body_end) {
                /* type indicator 0x00000001 (UTF-8) then 4-byte locale */
                if (data[body + 1] == 0 && data[body + 2] == 0 && data[body + 3] == 1)
                    get_meta_field(key, data + body + 8, body_end - body - 8,
                                   game, got_name, got_dev, got_desc);
            }
        } else {
            /* Item atom named by its four-byte key (e.g. a9nam, aART). */
            parse_meta_atoms(data, body, body_end, type, game, got_name, got_dev, got_desc);
        }
        pos += size;
    }
}

int vpod_play_read_bundle(const char *bundle_dir, const char *id, VpodPlayGame *game)
{
    if (!bundle_dir || !game) return -1;
    memset(game, 0, sizeof *game);
    copy_str(game->id, sizeof game->id, id ? id : "");
    copy_str(game->name, sizeof game->name, id ? id : "Game");

    char path[700];
    snprintf(path, sizeof path, "%s/Manifest.plist", bundle_dir);
    size_t len = 0;
    unsigned char *raw = read_file(path, &len);
    if (!raw) return -1;
    char name[128] = "", version[32] = "";
    plist_string((const char *)raw, "Name", name, sizeof name);
    plist_string((const char *)raw, "Version", version, sizeof version);
    free(raw);
    if (name[0]) copy_str(game->name, sizeof game->name, name);
    copy_str(game->version, sizeof game->version, version);

    snprintf(path, sizeof path, "%s/iTunesMetaData", bundle_dir);
    raw = read_file(path, &len);
    if (raw) {
        int got_name = 0, got_dev = 0, got_desc = 0;
        parse_meta_atoms(raw, 0, len, NULL, game, &got_name, &got_dev, &got_desc);
        free(raw);
    }

    snprintf(path, sizeof path, "%s/iTunesArtwork", bundle_dir);
    if (vpod_play_file_ok(path)) copy_str(game->icon, sizeof game->icon, path);
    if (!game->description[0]) {
        if (game->developer[0] && game->released[0])
            snprintf(game->description, sizeof game->description,
                     "Click-wheel game by %s, released %s.", game->developer, game->released);
        else if (game->developer[0])
            snprintf(game->description, sizeof game->description,
                     "Click-wheel game by %s.", game->developer);
        else
            copy_str(game->description, sizeof game->description, "Click-wheel game.");
    }
    return 0;
}

static void json_unescape(char *dst, size_t cap, const char *src, size_t len)
{
    size_t j = 0;
    for (size_t i = 0; i < len && j + 1 < cap; i++) {
        if (src[i] == '\\' && i + 1 < len) {
            char c = src[++i];
            if (c == 'n') dst[j++] = '\n';
            else if (c == 't') dst[j++] = '\t';
            else dst[j++] = c;
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = 0;
}

/* Extract a top-level string field from object text [obj, obj_end). */
static int json_field(const char *obj, const char *obj_end, const char *key,
                      char *out, size_t cap)
{
    char needle[64];
    snprintf(needle, sizeof needle, "\"%s\"", key);
    const char *p = obj;
    while ((p = strstr(p, needle)) && p < obj_end) {
        const char *q = p + strlen(needle);
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= obj_end || *q != ':') { p = q; continue; }
        q++;
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= obj_end || *q != '"') { p = q; continue; }
        q++;
        const char *e = q;
        while (e < obj_end) {
            if (*e == '\\') { e += 2; continue; }
            if (*e == '"') break;
            e++;
        }
        if (e > obj_end) return 0;
        size_t n = (size_t)(e - q);
        if (n >= cap) n = cap - 1;
        json_unescape(out, cap, q, n);
        return out[0] != 0;
    }
    return 0;
}

static const char *find_game_object(const char *json, const char *id,
                                    const char **obj_end)
{
    const char *keys[2] = { "\"guid\"", "\"id\"" };
    char idbuf[64];
    snprintf(idbuf, sizeof idbuf, "\"%s\"", id ? id : "");
    for (int k = 0; k < 2; k++) {
        const char *p = json;
        while ((p = strstr(p, keys[k])) != NULL) {
            const char *q = p + strlen(keys[k]);
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
            if (*q == ':') {
                q++;
                while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
                if (!strncmp(q, idbuf, strlen(idbuf))) {
                    /* Find the object start and its matching closing brace. */
                    const char *start = p;
                    while (start > json && *start != '{') start--;
                    if (*start != '{') { p = q; continue; }
                    const char *e = start;
                    int depth = 0, in_str = 0, esc = 0;
                    for (; *e; e++) {
                        if (in_str) {
                            if (esc) esc = 0;
                            else if (*e == '\\') esc = 1;
                            else if (*e == '"') in_str = 0;
                        } else {
                            if (*e == '"') in_str = 1;
                            else if (*e == '{') depth++;
                            else if (*e == '}') {
                                depth--;
                                if (depth == 0) { *obj_end = e + 1; return start; }
                            }
                        }
                    }
                    return NULL;
                }
            }
            p = q;
        }
    }
    return NULL;
}

void vpod_play_enrich(VpodPlayGame *games, int count, const char *metadata_json_path)
{
    if (!games || count <= 0 || !metadata_json_path || !*metadata_json_path) return;
    size_t len = 0;
    unsigned char *raw = read_file(metadata_json_path, &len);
    if (!raw) return;
    const char *json = (const char *)raw;
    const char *json_end = json + len;
    char dir[600];
    copy_str(dir, sizeof dir, metadata_json_path);
    char *slash = strrchr(dir, '/');
#ifdef _WIN32
    char *bslash = strrchr(dir, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
#endif
    if (slash) *slash = 0; else dir[0] = 0;

    for (int i = 0; i < count; i++) {
        VpodPlayGame *g = &games[i];
        const char *end = NULL;
        const char *obj = find_game_object(json, g->id, &end);
        char tmp[384];
        if (obj && end && end <= json_end) {
            if (json_field(obj, end, "name", tmp, sizeof tmp)) copy_str(g->name, sizeof g->name, tmp);
            if (json_field(obj, end, "version", tmp, sizeof tmp)) copy_str(g->version, sizeof g->version, tmp);
            if (json_field(obj, end, "developer", tmp, sizeof tmp)) copy_str(g->developer, sizeof g->developer, tmp);
            if (!g->developer[0] && json_field(obj, end, "publisher", tmp, sizeof tmp))
                copy_str(g->developer, sizeof g->developer, tmp);
            if (json_field(obj, end, "released", tmp, sizeof tmp)) copy_str(g->released, sizeof g->released, tmp);
            if (json_field(obj, end, "description", tmp, sizeof tmp)) copy_str(g->description, sizeof g->description, tmp);
            if (!vpod_play_file_ok(g->icon) && json_field(obj, end, "icon", tmp, sizeof tmp)) {
                char candidate[700];
                if (dir[0]) snprintf(candidate, sizeof candidate, "%s/%s", dir, tmp);
                else snprintf(candidate, sizeof candidate, "%s", tmp);
                if (vpod_play_file_ok(candidate)) copy_str(g->icon, sizeof g->icon, candidate);
            }
        }
        if (!g->description[0]) {
            if (g->developer[0] && g->released[0])
                snprintf(g->description, sizeof g->description, "Click-wheel game by %s, released %s.",
                         g->developer, g->released);
            else if (g->developer[0])
                snprintf(g->description, sizeof g->description, "Click-wheel game by %s.", g->developer);
            else
                copy_str(g->description, sizeof g->description, "Click-wheel game.");
        }
    }
    free(raw);
}

void vpod_play_usbdebug_settings(unsigned char debug_on[6], unsigned char diskmode_off[6])
{
    static const unsigned char on[6]  = { 1, 4, 1, 0, 0, 0 };
    static const unsigned char off[6] = { 1, 4, 0, 0, 0, 0 };
    if (debug_on) memcpy(debug_on, on, 6);
    if (diskmode_off) memcpy(diskmode_off, off, 6);
}

int vpod_play_status_exit(const char *text)
{
    return text && strstr(text, "exit") != NULL;
}

int vpod_play_status_launched(const char *text)
{
    return text && strstr(text, "launch row") != NULL;
}

void vpod_play_status_line(const char *text, char *buf, size_t cap)
{
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    if (!text || !*text) return;
    const char *p = strstr(text, "v7 ");
    if (p) p += 3;
    else p = text;
    size_t n = 0;
    while (p[n] && p[n] != '\r' && p[n] != '\n' && n + 1 < cap) n++;
    memcpy(buf, p, n);
    buf[n] = '\0';
}

const char *vpod_play_display_name(const char *name, int store_build)
{
    if (!name) return "";
    if (store_build && strlen(name) == 4 &&
        tolower((unsigned char)name[0]) == 'd' &&
        tolower((unsigned char)name[1]) == 'o' &&
        tolower((unsigned char)name[2]) == 'o' &&
        tolower((unsigned char)name[3]) == 'm') {
        return "Freedoom";
    }
    return name;
}
