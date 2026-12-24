/* check-itunesdb: read an iPod database the way a sync program does.
 *
 * Test harness, not part of the player. libgpod is the library iTunes-like
 * sync tools use to read and write an iPod's database; if it can parse the
 * database built by podium-library and list its tracks, the file is shaped
 * the way those tools expect. The player's own firmware is the final judge.
 *
 * Usage: check-itunesdb MOUNTPOINT
 *   MOUNTPOINT holds iPod_Control/iTunes/iTunesDB.
 * Prints "tracks: N" and one line per track (title, artist, album, ms).
 * Exit: 0 when it parsed (N may be 0: an initialized, empty iPod), 1 when it
 * did not, 2 on usage.
 */
#include <glib.h>
#include <gpod/itdb.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    GError *error = NULL;
    if (argc != 2) {
        fprintf(stderr, "usage: %s MOUNTPOINT\n", argv[0]);
        return 2;
    }
    Itdb_iTunesDB *db = itdb_parse(argv[1], &error);
    if (!db) {
        fprintf(stderr, "parse failed: %s\n", error ? error->message : "unknown error");
        if (error)
            g_error_free(error);
        return 1;
    }
    guint n = g_list_length(db->tracks);
    printf("tracks: %u\n", n);
    for (GList *l = db->tracks; l; l = l->next) {
        Itdb_Track *t = l->data;
        printf("%s\t%s\t%s\t%u ms\n",
               t->title ? t->title : "", t->artist ? t->artist : "",
               t->album ? t->album : "", t->tracklen);
    }
    itdb_free(db);
    return 0;
}
