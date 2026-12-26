/*
 * podium-playlists.h: /Playlists/NAME.m3u8 in the iPod's own library.
 *
 * Rockbox plays an .m3u8 as it is. The iPod's own software knows only the
 * playlists in its database, so podium-library writes every .m3u8 of the
 * Playlists folder there too: one that a YouTube Music page made while a list
 * came down, or one that somebody saved in Rockbox. The file stays the
 * original. When it changes, the playlist in the database changes; when it is
 * deleted, the playlist goes. Playlists of a computer are never touched.
 *
 * Included by podium-library.c after its buffer and iTunesDB helpers.
 */
#ifndef PODIUM_PLAYLISTS_H
#define PODIUM_PLAYLISTS_H

#define PLAYLIST_MARK 0x49524c50u       /* upper half of the id of every playlist made here */
#define PLAYLISTS_MAX 512
#define PLAYLIST_BYTES (4u << 20)

struct song_ref { char *path; uint32_t id; };           /* a location in the library and its song */
struct playlist { char title[TEXT_MAX]; uint64_t id; uint32_t mac; uint32_t *song; size_t n; };

static int by_song_path(const void *a, const void *b)
{
    return strcasecmp(((const struct song_ref *)a)->path, ((const struct song_ref *)b)->path);
}

static int by_name(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

/* Every song of the library by its location, with '/' for ':'. */
static struct song_ref *playlist_songs(const uint8_t *db, size_t n, size_t *n_out)
{
    size_t sd, end, o;
    uint32_t head, len, count;
    char loc[1024];
    *n_out = 0;
    if (!find_mhsd(db, n, 1, &sd, &head, &len) || len < head + 12) return NULL;
    end = sd + len; o = sd + head; count = rd32(db + o + 8);
    if (count > len / 0x14) return NULL;
    struct song_ref *s = calloc(count + 1u, sizeof *s);
    for (o += rd32(db + o + 4); s && count-- && o + 0x14 <= end; o += rd32(db + o + 8)) {
        if (rd32(db + o + 8) < 0x14 || rd32(db + o + 8) > end - o) break;
        if (!mhit_text(db + o, rd32(db + o + 8), 2, loc, sizeof loc)) continue;
        for (char *c = loc; *c; c++) if (*c == ':') *c = '/';
        if ((s[*n_out].path = strdup(loc))) s[(*n_out)++].id = rd32(db + o + 0x10);
    }
    if (s) qsort(s, *n_out, sizeof *s, by_song_path);
    return s;
}

/* Read one .m3u8. Its songs stand as /Music/x.m4a (Rockbox writes them so) or
 * relative to the Playlists folder. Lines that name no song of this library
 * are passed over. Returns 0 when nothing is left to list. */
static int playlist_read(const char *dir, const char *file, struct song_ref *songs, size_t n_songs, struct playlist *l)
{
    char path[1500], line[1100];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s", dir, file);
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (off_t)PLAYLIST_BYTES) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    memset(l, 0, sizeof *l);
    set_text(l->title, file, strlen(file) - 5);
    uint32_t hash = 2166136261u;
    for (const char *c = file; *c; c++) hash = (hash ^ (uint8_t)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 16777619u;
    l->id = (uint64_t)PLAYLIST_MARK << 32 | hash;
    l->mac = (uint32_t)st.st_mtime + MAC_EPOCH;
    size_t cap = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line, want[1200];
        if (!memcmp(s, "\xef\xbb\xbf", 3)) s += 3;
        s[strcspn(s, "\r\n")] = 0;
        if (!strncmp(s, "#PLAYLIST:", 10) && s[10]) set_text(l->title, s + 10, strlen(s + 10));
        if (!*s || *s == '#') continue;
        for (char *c = s; *c; c++) if (*c == '\\') *c = '/';
        if (*s == '/') snprintf(want, sizeof want, "%s", s);
        else if (!strncmp(s, "../", 3)) snprintf(want, sizeof want, "/%s", s + 3);
        else snprintf(want, sizeof want, "/Playlists/%s", s);
        struct song_ref key = { want, 0 }, *hit = bsearch(&key, songs, n_songs, sizeof *songs, by_song_path);
        if (!hit) continue;
        if (l->n == cap) {
            uint32_t *p = realloc(l->song, (cap = cap ? cap * 2 : 64) * sizeof *p);
            if (!p) break;
            l->song = p;
        }
        l->song[l->n++] = hit->id;
    }
    fclose(f);
    return l->n > 0;
}

/* The playlists of one dataset: a computer's as they are, then these. Returns 1
 * when that changed anything, -1 when the dataset is not one to write to. */
static int playlists_put(uint8_t **pb, size_t *pn, uint32_t kind, const struct playlist *lists, size_t n_lists)
{
    const uint8_t *b = *pb;
    size_t sd, end, o;
    uint32_t head, len, count, kept = 0, header = 0x6c;
    if (!find_mhsd(b, *pn, kind, &sd, &head, &len)) return 0;
    end = sd + len; o = sd + head;
    if (len < head + 12 || memcmp(b + o, "mhlp", 4) || rd32(b + o + 4) > end - o) return -1;
    count = rd32(b + o + 8);
    o += rd32(b + o + 4);
    struct buf out = { 0 };
    put(&out, b + sd, o - sd);
    for (; count--; o += rd32(b + o + 8)) {
        if (end - o < 0x6c || memcmp(b + o, "mhyp", 4) || rd32(b + o + 8) < 0x6c || rd32(b + o + 8) > end - o) { free(out.p); return -1; }
        if (rd32(b + o + 0x20) == PLAYLIST_MARK) continue;
        header = rd32(b + o + 4);
        put(&out, b + o, rd32(b + o + 8));
        kept++;
    }
    if (o != end || header < 0x6c || header > 0x400) { free(out.p); return -1; }
    for (size_t i = 0; i < n_lists; i++) {
        size_t at = rec_start(&out, "mhyp", header);
        u32(&out, 1); u32(&out, (uint32_t)lists[i].n); u32(&out, 0); u32(&out, lists[i].mac);
        u64(&out, lists[i].id); u32(&out, 0);
        u16(&out, 1); u16(&out, 0); u32(&out, 1);       /* one text record; not a podcast; in the list's own order */
        rec_header_end(&out, at, header);
        mhod_string(&out, 1, lists[i].title);
        for (size_t k = 0; k < lists[i].n; k++) {
            size_t it = rec_start(&out, "mhip", 0x4c);
            u32(&out, 1); u32(&out, 0); u32(&out, 0);
            u32(&out, lists[i].song[k]); u32(&out, lists[i].mac); u32(&out, 0);
            rec_header_end(&out, it, 0x4c);
            mhod_position(&out, (uint32_t)k + 1);
            rec_end(&out, it);
        }
        rec_end(&out, at);
    }
    set32(&out, 8, (uint32_t)out.n);
    set32(&out, head + 8, kept + (uint32_t)n_lists);
    int changed = out.n != len || memcmp(out.p, b + sd, len) != 0;
    if (changed && buf_splice(pb, pn, sd, len, out.p, out.n) != 0) changed = -1;
    if (changed > 0) wr32(*pb + 8, (uint32_t)*pn);
    free(out.p);
    return changed;
}

/* Bring the library `db` in step with <disk>/Playlists, before it is signed.
 * Returns 1 when it changed. */
static int playlists_apply(const char *disk, uint8_t **pdb, size_t *pn)
{
    char dir[1200], *name[PLAYLISTS_MAX];
    struct playlist *lists = calloc(PLAYLISTS_MAX, sizeof *lists);
    struct dirent *e;
    size_t n = 0, n_lists = 0, n_songs = 0;
    int changed = 0;
    snprintf(dir, sizeof dir, "%s/Playlists", disk);
    DIR *d = opendir(dir);
    while (lists && d && n < PLAYLISTS_MAX && (e = readdir(d))) {
        size_t len = strlen(e->d_name);
        if (e->d_name[0] == '.' || len < 6 || strcasecmp(e->d_name + len - 5, ".m3u8")) continue;
        if ((name[n] = strdup(e->d_name))) n++;
    }
    if (d) closedir(d);
    qsort(name, n, sizeof *name, by_name);
    struct song_ref *songs = playlist_songs(*pdb, *pn, &n_songs);
    for (size_t i = 0; i < n; i++) {
        if (songs && playlist_read(dir, name[i], songs, n_songs, &lists[n_lists])) n_lists++;
        else if (songs) free(lists[n_lists].song);
        free(name[i]);
    }
    /* The iPod reads dataset 3 where there is one (2 with podcasts grouped). */
    for (uint32_t kind = 2; songs && lists && kind <= 3; kind++)
        if (playlists_put(pdb, pn, kind, lists, n_lists) > 0) changed = 1;
    if (changed) printf("podium-library: %zu playlist(s) from the Playlists folder\n", n_lists);
    for (size_t i = 0; i < n_lists; i++) free(lists[i].song);
    for (size_t i = 0; i < n_songs; i++) free(songs[i].path);
    free(songs); free(lists);
    return changed;
}

#endif
