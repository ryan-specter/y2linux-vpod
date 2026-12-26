/*
 * podium-playcounts.h: what the iPod counted, kept when songs come and go.
 *
 * iPod_Control/iTunes/Play Counts is the iPod's own file: for every song the
 * plays, skips, stars, last play and stopping place since the last sync, one
 * entry each, in the library's order. The iPod passes over all of it when the
 * number of entries is not the number of songs (PlayCounts_Read, 0x080a9e48),
 * and then begins a new file with nothing in it. A computer reads it by place,
 * too. So one song more in the library used to cost every play count and star
 * given since the last sync.
 *
 * Included by podium-library.c after its iTunesDB helpers.
 */
#ifndef PODIUM_PLAYCOUNTS_H
#define PODIUM_PLAYCOUNTS_H

#define PLAY_COUNTS "iPod_Control/iTunes/Play Counts"

struct place { const char *song; uint32_t at; };    /* a location in the library and its place there */

static int by_song(const void *a, const void *b)
{
    return strcasecmp(((const struct place *)a)->song, ((const struct place *)b)->song);
}

/* The songs of library `db` sorted by location, each with its place; the names
 * live in `songs`. NULL when the library is damaged or a song has no location. */
static struct place *places_of(const uint8_t *db, size_t n, struct loc_list *songs)
{
    uint32_t count, tid;
    uint64_t dbid;
    size_t end;
    struct place *p;

    if (!db || scan_mhlt(db, n, songs, &count, &tid, &dbid, &end) != 1 || songs->n != count) return NULL;
    p = malloc((count + 1u) * sizeof *p);
    for (uint32_t i = 0; p && i < count; i++) p[i] = (struct place){ songs->items[i], i };
    if (p) qsort(p, count, sizeof *p, by_song);
    return p;
}

/* Put the entries into the order of the new library `db`. Called while the
 * drive still has the old one. A song that is new gets an entry of zeros. */
static void playcounts_follow(const char *disk, const uint8_t *db, size_t n)
{
    char path[1200];
    struct loc_list was = { 0 }, is = { 0 };
    uint32_t songs, tid;
    uint64_t dbid;
    size_t old_n = 0, have = 0, end;

    snprintf(path, sizeof path, "%s/" PLAY_COUNTS, disk);
    uint8_t *f = itunesdb_load(path, &have), *out = NULL;
    if (!f) return;                                 /* nothing counted since the last sync */
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesDB", disk);
    uint8_t *old = itunesdb_load(path, &old_n);
    struct place *places = places_of(old, old_n, &was);
    size_t head = rd32(f + 4), size = rd32(f + 8);

    if (places && !memcmp(f, "mhdp", 4) && rd32(f + 12) == was.n && head >= 16 && head <= have && size &&
        was.n <= (have - head) / size &&
        scan_mhlt(db, n, &is, &songs, &tid, &dbid, &end) == 1 && is.n == songs &&
        (out = calloc(1, head + size * songs))) {
        memcpy(out, f, head);
        wr32(out + 12, songs);
        for (uint32_t i = 0; i < songs; i++) {
            struct place key = { is.items[i], 0 };
            struct place *at = bsearch(&key, places, was.n, sizeof key, by_song);
            if (at) memcpy(out + head + i * size, f + head + at->at * size, size);
        }
        if ((songs != was.n || memcmp(out, f, head + size * songs)) &&
            replace_file(written(path, sizeof path, disk, PLAY_COUNTS), out, head + size * songs) != 0)
            perror("podium-library: Play Counts");
    }
    free(out); free(places); free(old); free(f);
    loc_list_free(&was); loc_list_free(&is);
}

#endif
