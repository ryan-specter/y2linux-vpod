/* gpod-add: write an iTunesDB with libgpod on a mounted iPod volume.
 *
 * usage: gpod-add MOUNTPOINT FILE TITLE ARTIST ALBUM SECONDS [FILE ...]
 * Parses the volume's database if there is one (else starts empty), copies
 * each file into iPod_Control/Music with libgpod's own naming, adds it to the
 * master playlist and writes the database. libgpod reads the device's GUID
 * from iPod_Control/Device/SysInfoExtended and signs the database with it.
 * Test tool for the rig; it does not set artwork, ratings or play counts.
 */
#include <gpod/itdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

int main(int argc, char **argv)
{
    GError *err = NULL;
    if (argc < 7 || (argc - 2) % 5) {
        fprintf(stderr, "usage: %s MOUNT FILE TITLE ARTIST ALBUM SECONDS ...\n", argv[0]);
        return 2;
    }
    Itdb_iTunesDB *db = itdb_parse(argv[1], NULL);
    if (!db) {
        db = itdb_new();
        itdb_set_mountpoint(db, argv[1]);
        Itdb_Playlist *mpl = itdb_playlist_new("vPod", FALSE);
        itdb_playlist_set_mpl(mpl);
        itdb_playlist_add(db, mpl, -1);
    }
    for (int i = 2; i + 4 < argc; i += 5) {
        struct stat st;
        if (stat(argv[i], &st)) { perror(argv[i]); return 1; }
        Itdb_Track *t = itdb_track_new();
        t->title = g_strdup(argv[i + 1]);
        t->artist = g_strdup(argv[i + 2]);
        t->album = g_strdup(argv[i + 3]);
        t->tracklen = atoi(argv[i + 4]) * 1000;   /* milliseconds */
        t->size = (guint32)st.st_size;
        t->samplerate = 44100;
        t->mediatype = ITDB_MEDIATYPE_AUDIO;
        t->filetype = g_strdup(g_str_has_suffix(argv[i], ".M4A") ? "AAC audio file" : "MPEG audio file");
        itdb_track_add(db, t, -1);
        itdb_playlist_add_track(itdb_playlist_mpl(db), t, -1);
        if (!itdb_cp_track_to_ipod(t, argv[i], &err)) {
            fprintf(stderr, "copy %s: %s\n", argv[i], err ? err->message : "?");
            return 1;
        }
        printf("added %s -> %s\n", t->title, t->ipod_path);
    }
    if (!itdb_write(db, &err)) {
        fprintf(stderr, "write: %s\n", err ? err->message : "?");
        return 1;
    }
    printf("wrote %u tracks\n", g_list_length(db->tracks));
    itdb_free(db);
    return 0;
}
