/*
 * ipod-lib-sync: inspect or extend an iPod library through libgpod.
 *
 * libgpod owns the iTunesDB format: it parses the mounted library, assigns the
 * new track an ID and an on-device path, writes the audio file into a Music
 * directory, and rewrites the database with its checksum. This tool is the
 * reproducible form of the compatibility-layer sync proof; it deliberately
 * does not implement its own database writer, artwork handling or a sync
 * policy.
 *
 * Usage:
 *   ipod-lib-sync list MOUNT
 *   ipod-lib-sync add  MOUNT SRC TITLE ARTIST
 *
 * MOUNT is a directory containing iPod_Control/iTunes/iTunesDB. `add` copies
 * SRC into the device's Music tree, adds one audio track to the master
 * playlist and commits the database. It prints the assigned track ID and
 * path, which a later `list` run must show again.
 *
 * Build on a host with libgpod development files:
 *   cc -O2 -o ipod-lib-sync tools/ipod-lib-sync.c \
 *      $(pkg-config --cflags --libs libgpod-1.0 glib-2.0)
 */

#include <gpod/itdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* Print the database version and every track's stable fields. */
static int list_tracks(const char *mount) {
    GError *err = NULL;
    Itdb_iTunesDB *db = itdb_parse(mount, &err);
    if (!db) {
        fprintf(stderr, "parse: %s\n", err ? err->message : "unknown error");
        return 1;
    }
    printf("version=%u tracks=%u playlists=%u\n", db->version,
           g_list_length(db->tracks), g_list_length(db->playlists));
    for (GList *l = db->tracks; l; l = l->next) {
        Itdb_Track *t = l->data;
        printf("id=%u title=%s artist=%s path=%s size=%u\n", t->id,
               t->title ? t->title : "", t->artist ? t->artist : "",
               t->ipod_path ? t->ipod_path : "", t->size);
    }
    itdb_free(db);
    return 0;
}

/* Copy SRC into the library, attach it to the master playlist and write. */
static int add_track(const char *mount, const char *src, const char *title,
                     const char *artist) {
    GError *err = NULL;
    struct stat st;
    if (stat(src, &st) != 0) {
        perror("stat");
        return 1;
    }
    Itdb_iTunesDB *db = itdb_parse(mount, &err);
    if (!db) {
        fprintf(stderr, "parse: %s\n", err ? err->message : "unknown error");
        return 1;
    }
    Itdb_Track *t = itdb_track_new();
    t->title = g_strdup(title);
    t->artist = g_strdup(artist);
    t->album = g_strdup("Compatibility Layer");
    t->genre = g_strdup("Test");
    t->track_nr = 1;
    t->tracks = 1;
    t->year = 2026;
    t->bitrate = 128;
    t->samplerate = 44100;
    t->tracklen = 3000;
    t->size = st.st_size;
    t->mediatype = ITDB_MEDIATYPE_AUDIO;
    t->filetype = g_strdup("mp3");

    /* libgpod requires the track to belong to the database before it can
     * choose a Music/F## path and copy the file there. */
    itdb_track_add(db, t, -1);
    if (!itdb_cp_track_to_ipod(t, src, &err)) {
        fprintf(stderr, "copy: %s\n", err ? err->message : "unknown error");
        return 1;
    }
    itdb_playlist_add_track(itdb_playlist_mpl(db), t, -1);
    if (!itdb_write(db, &err)) {
        fprintf(stderr, "write: %s\n", err ? err->message : "unknown error");
        return 1;
    }
    printf("added id=%u path=%s size=%u\n", t->id, t->ipod_path, t->size);
    itdb_free(db);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "list") == 0)
        return list_tracks(argv[2]);
    if (argc == 6 && strcmp(argv[1], "add") == 0)
        return add_track(argv[2], argv[3], argv[4], argv[5]);
    fprintf(stderr,
            "usage: %s list MOUNT\n"
            "       %s add  MOUNT SRC TITLE ARTIST\n",
            argv[0], argv[0]);
    return 2;
}
