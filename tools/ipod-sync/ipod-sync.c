/*
 * ipod-sync: add audio files to an iPod's music library from a computer,
 * the way a music manager syncs (through libgpod): the file is copied into
 * iPod_Control/Music and a track is added to the iTunesDB and the master
 * playlist. Used to check that an Iridium player in disk mode syncs like an
 * iPod.
 *
 * Usage: ipod-sync MOUNTPOINT FILE...      (add the files)
 *        ipod-sync MOUNTPOINT --list       (print the library)
 * Tags are taken from the file name "Artist - Title.ext" when present.
 * Exit status 0 when the database was written.
 */
#include <gpod/itdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* Fill title and artist from "Artist - Title.ext". */
static void tags_from_name(Itdb_Track *t, const char *path)
{
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    char name[512];
    snprintf(name, sizeof name, "%s", base);
    char *dot = strrchr(name, '.');
    if (dot) *dot = 0;
    char *sep = strstr(name, " - ");
    if (sep) {
        *sep = 0;
        t->artist = g_strdup(name);
        t->title = g_strdup(sep + 3);
    } else {
        t->title = g_strdup(name);
    }
    t->album = g_strdup("Iridium sync test");
    t->filetype = g_strdup("MPEG audio file");
}

int main(int argc, char **argv)
{
    GError *err = NULL;
    if (argc < 3) { fprintf(stderr, "usage: ipod-sync MOUNTPOINT FILE... | --list\n"); return 2; }
    Itdb_iTunesDB *db = itdb_parse(argv[1], &err);
    if (!db) { fprintf(stderr, "ipod-sync: cannot read the library: %s\n", err ? err->message : "?"); return 1; }
    if (!strcmp(argv[2], "--list")) {
        for (GList *l = db->tracks; l; l = l->next) {
            Itdb_Track *t = l->data;
            printf("%s - %s\n", t->artist ? t->artist : "?", t->title ? t->title : "?");
        }
        printf("%u tracks\n", g_list_length(db->tracks));
        return 0;
    }
    Itdb_Playlist *mpl = itdb_playlist_mpl(db);
    for (int i = 2; i < argc; i++) {
        struct stat st;
        if (stat(argv[i], &st) < 0) { perror(argv[i]); continue; }
        Itdb_Track *t = itdb_track_new();
        tags_from_name(t, argv[i]);
        t->size = (guint32)st.st_size;
        t->tracklen = 180000;          /* the player measures the real length */
        t->bitrate = 128;
        t->samplerate = 44100;
        itdb_track_add(db, t, -1);
        itdb_playlist_add_track(mpl, t, -1);
        if (!itdb_cp_track_to_ipod(t, argv[i], &err)) {
            fprintf(stderr, "ipod-sync: %s: %s\n", argv[i], err ? err->message : "copy failed");
            return 1;
        }
        printf("added %s -> %s\n", argv[i], t->ipod_path);
    }
    if (!itdb_write(db, &err)) { fprintf(stderr, "ipod-sync: write failed: %s\n", err ? err->message : "?"); return 1; }
    printf("library written: %u tracks\n", g_list_length(db->tracks));
    return 0;
}
