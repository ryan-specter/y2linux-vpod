/* Installed games, the shared game catalog (the rows vpod-install-ctl serves
 * as kind/id/name/version/author/bytes/url/sha256), and installing a package
 * into Reprise/Games or Reprise/Apps on the drive.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "vpod.h"
#include "y2json.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static bool is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool is_file(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool numeric_id(const char *s) {
    if (!*s) return false;
    for (; *s; s++)
        if (!isdigit((unsigned char)*s)) return false;
    return true;
}

static void lower_copy(char *out, size_t size, const char *in) {
    size_t i = 0;
    for (; in[i] && i + 1 < size; i++) out[i] = (char)tolower((unsigned char)in[i]);
    out[i] = 0;
}

static bool has_suffix_ci(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    if (n < m) return false;
    for (size_t i = 0; i < m; i++)
        if (tolower((unsigned char)s[n - m + i]) != tolower((unsigned char)suffix[i])) return false;
    return true;
}

#define ICON_BOX_W 124
#define ICON_BOX_H 64

static void decode_icon(vpod_game *g) {
    if (!g->icon[0]) return;
    size_t size = 0;
    char *data = vpod_read_file(g->icon, &size);
    if (!data) return;
    int w = 0, h = 0;
    uint32_t *pixels = y2_picture(data, size, &w, &h);
    free(data);
    if (!pixels) return;
    int to_w = w, to_h = h;
    if (w > ICON_BOX_W || h > ICON_BOX_H) {
        if ((int64_t)w * ICON_BOX_H >= (int64_t)h * ICON_BOX_W) {
            to_w = ICON_BOX_W;
            to_h = (int)((int64_t)h * ICON_BOX_W / w);
        } else {
            to_h = ICON_BOX_H;
            to_w = (int)((int64_t)w * ICON_BOX_H / h);
        }
    }
    if (to_w != w || to_h != h) {
        uint32_t *small = y2_resize(pixels, w, h, to_w, to_h);
        if (small) { free(pixels); pixels = small; }
        else { to_w = w; to_h = h; }
    }
    if (to_w > ICON_BOX_W) to_w = ICON_BOX_W;
    if (to_h > ICON_BOX_H) to_h = ICON_BOX_H;
    g->icon_px = pixels;
    g->icon_w = to_w;
    g->icon_h = to_h;
}

static int game_cmp(const void *a, const void *b) {
    const vpod_game *x = a, *y = b;
    char lx[128], ly[128];
    lower_copy(lx, sizeof lx, x->name);
    lower_copy(ly, sizeof ly, y->name);
    int c = strcmp(lx, ly);
    return c ? c : strcmp(x->id, y->id);
}

static void scan_group(const char *drive_dir, const char *group, vpod_game *out, int *count, int max) {
    char base[640];
    snprintf(base, sizeof base, "%s/Reprise/%s", drive_dir, group);
    DIR *d = opendir(base);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' || *count >= max) continue;
        char dir[900], manifest_path[1024];
        snprintf(dir, sizeof dir, "%s/%s", base, e->d_name);
        if (!is_dir(dir)) continue;
        snprintf(manifest_path, sizeof manifest_path, "%s/Manifest.plist", dir);
        if (!is_file(manifest_path)) continue;
        size_t size = 0;
        char *xml = vpod_read_file(manifest_path, &size);
        if (!xml) continue;
        vpod_game *g = &out[(*count)++];
        memset(g, 0, sizeof *g);
        snprintf(g->id, sizeof g->id, "%s", e->d_name);
        if (!plist_get_string(xml, "Name", g->name, sizeof g->name) || !g->name[0])
            snprintf(g->name, sizeof g->name, "%s", e->d_name);
        plist_get_string(xml, "GUID", g->guid, sizeof g->guid);
        plist_get_string(xml, "Version", g->version, sizeof g->version);
        if (!plist_get_string(xml, "Author", g->author, sizeof g->author) &&
            !plist_get_string(xml, "Publisher", g->author, sizeof g->author))
            plist_get_string(xml, "Artist", g->author, sizeof g->author);
        snprintf(g->source, sizeof g->source, "%s", numeric_id(g->id) ? "Click-wheel" : "RepriseOS");
        char icon[900];
        snprintf(icon, sizeof icon, "%s/iTunesArtwork", dir);
        if (is_file(icon)) {
            snprintf(g->icon, sizeof g->icon, "%s", icon);
        } else {
            char artwork[128] = "";
            if (plist_get_string(xml, "LaunchingArtwork", artwork, sizeof artwork) &&
                (has_suffix_ci(artwork, ".png") || has_suffix_ci(artwork, ".jpg") ||
                 has_suffix_ci(artwork, ".jpeg"))) {
                snprintf(icon, sizeof icon, "%s/%s", dir, artwork);
                if (is_file(icon)) snprintf(g->icon, sizeof g->icon, "%s", icon);
            }
            if (!g->icon[0]) {
                char assets[900];
                snprintf(assets, sizeof assets, "%s/assets", dir);
                DIR *ad = opendir(assets);
                if (ad) {
                    struct dirent *ae;
                    while ((ae = readdir(ad)) != NULL) {
                        if (!has_suffix_ci(ae->d_name, ".png")) continue;
                        snprintf(icon, sizeof icon, "%s/%s", assets, ae->d_name);
                        if (is_file(icon)) {
                            snprintf(g->icon, sizeof g->icon, "%s", icon);
                            break;
                        }
                    }
                    closedir(ad);
                }
            }
        }
        free(xml);
        decode_icon(g);
    }
    closedir(d);
}

int games_scan(const char *drive_dir, vpod_game *out, int max) {
    int count = 0;
    scan_group(drive_dir, "Games", out, &count, max);
    scan_group(drive_dir, "Apps", out, &count, max);
    qsort(out, (size_t)count, sizeof *out, game_cmp);
    return count;
}

void games_free(vpod_game *games, int count) {
    for (int i = 0; i < count; i++) free(games[i].icon_px);
    for (int i = 0; i < count; i++) games[i].icon_px = NULL;
}

static const y2_json *find_list(const y2_json *root) {
    if (!root) return NULL;
    if (y2_json_first(root)) return root;
    static const char *const keys[] = {"items", "games", "packages", "entries", "apps"};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        const y2_json *list = y2_json_at(root, keys[i]);
        if (list && y2_json_first(list)) return list;
    }
    return NULL;
}

int catalog_load(const char *path, vpod_catalog_item *out, int max) {
    size_t size = 0;
    char *text = vpod_read_file(path, &size);
    if (!text) return 0;
    y2_json *root = y2_json_read(text);
    free(text);
    if (!root) return 0;
    const y2_json *list = find_list(root);
    int count = 0;
    for (const y2_json *e = y2_json_first(list); e && count < max; e = y2_json_next(e)) {
        const char *kind = y2_json_text(e, "kind");
        if (!kind[0]) kind = "game";
        if (strcmp(kind, "game") && strcmp(kind, "games") && strcmp(kind, "reprise") &&
            strcmp(kind, "clickwheel"))
            continue;
        const char *id = y2_json_text(e, "id");
        if (!id[0]) continue;
        vpod_catalog_item *it = &out[count];
        memset(it, 0, sizeof *it);
        snprintf(it->kind, sizeof it->kind, "%s", strcmp(kind, "clickwheel") ? "game" : "clickwheel");
        snprintf(it->id, sizeof it->id, "%s", id);
        const char *name = y2_json_text(e, "name");
        if (!name[0]) name = id;
        snprintf(it->name, sizeof it->name, "%s", name);
        snprintf(it->version, sizeof it->version, "%s", y2_json_text(e, "version"));
        snprintf(it->author, sizeof it->author, "%s", y2_json_text(e, "author"));
        snprintf(it->description, sizeof it->description, "%s", y2_json_text(e, "description"));
        snprintf(it->url, sizeof it->url, "%s", y2_json_text(e, "url"));
        snprintf(it->media_url, sizeof it->media_url, "%s", y2_json_text(e, "media_url"));
        if (!it->url[0]) snprintf(it->url, sizeof it->url, "%s", it->media_url);
        if (!it->media_url[0]) snprintf(it->media_url, sizeof it->media_url, "%s", it->url);
        if (!it->url[0]) continue;
        snprintf(it->sha256, sizeof it->sha256, "%s", y2_json_text(e, "sha256"));
        it->bytes = y2_json_number(e, "bytes");
        count++;
    }
    y2_json_free(root);
    return count;
}

void games_enrich(vpod_game *games, int count, const vpod_catalog_item *items, int item_count) {
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < item_count; j++) {
            if (strcasecmp(games[i].id, items[j].id)) continue;
            if (!games[i].author[0]) snprintf(games[i].author, sizeof games[i].author, "%s", items[j].author);
            if (!games[i].description[0])
                snprintf(games[i].description, sizeof games[i].description, "%s", items[j].description);
            if (!games[i].bytes) games[i].bytes = items[j].bytes;
            if (!games[i].version[0]) snprintf(games[i].version, sizeof games[i].version, "%s", items[j].version);
            snprintf(games[i].source, sizeof games[i].source, "%s",
                     !strcmp(items[j].kind, "clickwheel") ? "Click-wheel" : "RepriseOS");
            break;
        }
    }
}

void catalog_mark_installed(vpod_catalog_item *items, int count, const vpod_game *games, int game_count) {
    for (int i = 0; i < count; i++) {
        items[i].installed = false;
        for (int j = 0; j < game_count; j++) {
            if (!strcasecmp(items[i].id, games[j].id)) {
                items[i].installed = true;
                break;
            }
        }
    }
}

bool play_stage_request(const vpod_env *env, const char *request, char *err, size_t errsz) {
    if (!is_file(env->play_rvx_path)) {
        snprintf(err, errsz, "Play Launcher extension missing from the app package");
        return false;
    }
    char ext_dir[700], data_dir[700], ext_dst[800], req_path[900];
    snprintf(ext_dir, sizeof ext_dir, "%s/Reprise/Extensions", env->drive_dir);
    snprintf(data_dir, sizeof data_dir, "%s/Reprise/Data/Extensions/play-launcher", env->drive_dir);
    if (!vpod_mkdirs(ext_dir) || !vpod_mkdirs(data_dir)) {
        snprintf(err, errsz, "Cannot prepare the drive");
        return false;
    }
    snprintf(ext_dst, sizeof ext_dst, "%s/play-launcher.rvx", ext_dir);
    if (!is_file(ext_dst) || !vpod_copy_file(env->play_rvx_path, ext_dst)) {
        if (!vpod_copy_file(env->play_rvx_path, ext_dst)) {
            snprintf(err, errsz, "Cannot install the Play Launcher extension");
            return false;
        }
    }
    snprintf(req_path, sizeof req_path, "%s/request", data_dir);
    char line[128];
    int n = snprintf(line, sizeof line, "%s\n", request);
    if (n <= 0 || !vpod_write_file(req_path, line, (size_t)n)) {
        snprintf(err, errsz, "Cannot stage the launch request");
        return false;
    }
    return true;
}

/* ---- Installing a catalog package ---- */

typedef struct {
    const vpod_install_hooks *hooks;
    const char *phase;
} wait_ctx;

static int wait_child_animated(int pid, const vpod_install_hooks *hooks, const char *phase) {
    int st = 0;
    if (pid <= 0) return -1;
    for (;;) {
        pid_t got = waitpid((pid_t)pid, &st, WNOHANG);
        if (got == pid) return st;
        if (got < 0 && errno != EINTR) return -1;
        if (hooks && hooks->tick) hooks->tick(hooks->user, phase);
        if (hooks && hooks->cancelled && hooks->cancelled(hooks->user)) {
            kill(pid, SIGTERM);
            waitpid((pid_t)pid, &st, 0);
            return -2;
        }
        usleep(30 * 1000);
    }
}

static bool copy_tree(const char *src, const char *dst, bool clean_root_manifest) {
    if (!vpod_mkdirs(dst)) return false;
    DIR *d = opendir(src);
    if (!d) return false;
    struct dirent *e;
    bool ok = true;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char s[1200], t[1200];
        snprintf(s, sizeof s, "%s/%s", src, e->d_name);
        snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
        struct stat st;
        if (lstat(s, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!copy_tree(s, t, false)) ok = false;
        } else if (S_ISREG(st.st_mode)) {
            if (clean_root_manifest && !strcmp(e->d_name, "Manifest.plist")) {
                size_t size = 0;
                char *xml = vpod_read_file(s, &size);
                if (!xml) { ok = false; continue; }
                size_t out_size = 0;
                char *clean = plist_clean_clickwheel_manifest(xml, &out_size);
                free(xml);
                if (!clean) { ok = false; continue; }
                if (!vpod_write_file(t, clean, out_size)) ok = false;
                free(clean);
            } else if (!vpod_copy_file(s, t)) {
                ok = false;
            }
        }
    }
    closedir(d);
    return ok;
}

static bool skip_clickwheel_file(const char *name) {
    return has_suffix_ci(name, ".sinf") || !strcmp(name, "Manifest.plist.p7b") ||
           !strncmp(name, "._", 2) || !strcmp(name, ".DS_Store");
}

static bool copy_clickwheel_bundle(const char *src, const char *dst) {
    if (!vpod_mkdirs(dst)) return false;
    DIR *d = opendir(src);
    if (!d) return false;
    struct dirent *e;
    bool ok = true;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (skip_clickwheel_file(e->d_name)) continue;
        char s[1200], t[1200];
        snprintf(s, sizeof s, "%s/%s", src, e->d_name);
        snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
        struct stat st;
        if (lstat(s, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!copy_tree(s, t, false)) ok = false;
        } else if (S_ISREG(st.st_mode)) {
            if (!strcmp(e->d_name, "Manifest.plist")) {
                size_t size = 0;
                char *xml = vpod_read_file(s, &size);
                if (!xml) { ok = false; continue; }
                size_t out_size = 0;
                char *clean = plist_clean_clickwheel_manifest(xml, &out_size);
                free(xml);
                if (!clean) { ok = false; continue; }
                if (!vpod_write_file(t, clean, out_size)) ok = false;
                free(clean);
            } else if (!vpod_copy_file(s, t)) {
                ok = false;
            }
        }
    }
    closedir(d);
    return ok;
}

static bool install_extracted(const vpod_env *env, const vpod_catalog_item *item, const char *stage,
                              char *err, size_t errsz) {
    /* RepriseOS homebrew packages carry Reprise/Games/<id> or Reprise/Apps/<id>. */
    static const char *const groups[] = {"Games", "Apps"};
    bool installed = false;
    for (size_t gi = 0; gi < 2; gi++) {
        char base[900];
        snprintf(base, sizeof base, "%s/Reprise/%s", stage, groups[gi]);
        DIR *d = opendir(base);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            char src[1200], manifest[1300], dst[900];
            snprintf(src, sizeof src, "%s/%s", base, e->d_name);
            snprintf(manifest, sizeof manifest, "%s/Manifest.plist", src);
            if (!is_dir(src) || !is_file(manifest)) continue;
            snprintf(dst, sizeof dst, "%s/Reprise/%s/%s", env->drive_dir, groups[gi], e->d_name);
            vpod_rm_rf(dst);
            if (copy_tree(src, dst, false)) installed = true;
        }
        closedir(d);
    }
    if (installed) return true;
    /* Click-wheel packages are flat: Manifest.plist and the game files at the root. */
    char root_manifest[900];
    snprintf(root_manifest, sizeof root_manifest, "%s/Manifest.plist", stage);
    char bundle[900];
    snprintf(bundle, sizeof bundle, "%s", stage);
    if (!is_file(root_manifest)) {
        /* Or one folder deep. */
        DIR *d = opendir(stage);
        bool found = false;
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                if (e->d_name[0] == '.') continue;
                char cand[1200], m[1300];
                snprintf(cand, sizeof cand, "%s/%s", stage, e->d_name);
                snprintf(m, sizeof m, "%s/Manifest.plist", cand);
                if (is_dir(cand) && is_file(m)) {
                    snprintf(bundle, sizeof bundle, "%s", cand);
                    found = true;
                    break;
                }
            }
            closedir(d);
        }
        if (!found) {
            snprintf(err, errsz, "No game package found in the download");
            return false;
        }
    }
    char dst[900];
    snprintf(dst, sizeof dst, "%s/Reprise/Games/%s", env->drive_dir, item->id);
    vpod_rm_rf(dst);
    if (!copy_clickwheel_bundle(bundle, dst)) {
        snprintf(err, errsz, "Cannot copy the game onto the drive");
        return false;
    }
    return true;
}

bool catalog_install(const vpod_env *env, const vpod_catalog_item *item,
                     const vpod_install_hooks *hooks, char *err, size_t errsz) {
    char stage[700], zip[700];
    snprintf(stage, sizeof stage, "%s/stage", env->state_dir);
    snprintf(zip, sizeof zip, "%s/download.zip", env->state_dir);
    vpod_rm_rf(stage);
    unlink(zip);
    if (!vpod_mkdirs(env->state_dir)) {
        snprintf(err, errsz, "Cannot write to app storage");
        return false;
    }
    /* Download: the media URL first (packages kept in LFS), then the raw URL. */
    int st = -1;
    const char *urls[2] = {item->media_url, item->url};
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!urls[attempt] || !urls[attempt][0]) continue;
        if (attempt == 1 && urls[1] == urls[0]) break;
        if (attempt == 1 && !strcmp(urls[1], urls[0])) break;
        char *argv[] = {"curl", "-fsSL", "--connect-timeout", "10", "--max-time", "900",
                        "-o", zip, (char *)urls[attempt], NULL};
        int pid = vpod_spawn_tool(argv);
        if (pid < 0) continue;
        int rc = wait_child_animated(pid, hooks, "Downloading");
        if (rc == -2) {
            snprintf(err, errsz, "Cancelled");
            unlink(zip);
            return false;
        }
        st = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
        if (st == 0 && is_file(zip)) break;
    }
    if (st != 0 || !is_file(zip)) {
        unlink(zip);
        snprintf(err, errsz, "Download failed — check Wi-Fi and try again");
        return false;
    }
    if (item->sha256[0]) {
        char hex[65];
        if (vpod_sha256_file(zip, hex) && strcasecmp(hex, item->sha256)) {
            unlink(zip);
            snprintf(err, errsz, "Downloaded file failed its SHA-256 check");
            return false;
        }
    }
    if (!vpod_mkdirs(stage)) {
        unlink(zip);
        snprintf(err, errsz, "Cannot unpack the download");
        return false;
    }
    char *argv[] = {"unzip", "-q", "-o", zip, "-d", stage, NULL};
    int pid = vpod_spawn_tool(argv);
    int rc = pid < 0 ? -1 : wait_child_animated(pid, hooks, "Installing");
    unlink(zip);
    if (rc == -2) {
        vpod_rm_rf(stage);
        snprintf(err, errsz, "Cancelled");
        return false;
    }
    if (pid < 0 || !WIFEXITED(rc) || WEXITSTATUS(rc) != 0) {
        vpod_rm_rf(stage);
        snprintf(err, errsz, "The package could not be unpacked");
        return false;
    }
    bool ok = install_extracted(env, item, stage, err, errsz);
    vpod_rm_rf(stage);
    return ok;
}
