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
#include <strings.h>
#include <sys/stat.h>

/* Fill title and artist from "Artist - Title.ext", and name the container
 * from the extension. libgpod uses the file type to choose the on-device
 * extension; telling it "MPEG audio file" for an AAC source would give the
 * guest an .m4a file named .mp3, which its decoder will not open. */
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
    const char *ext = strrchr(base, '.');
    if (ext && (!strcasecmp(ext, ".m4a") || !strcasecmp(ext, ".aac") ||
                !strcasecmp(ext, ".m4b")))
        t->filetype = g_strdup("AAC audio file");
    else if (ext && (!strcasecmp(ext, ".m4v") || !strcasecmp(ext, ".mp4") ||
                     !strcasecmp(ext, ".mov")))
        t->filetype = g_strdup("MPEG-4 video file");
    else
        t->filetype = g_strdup("MPEG audio file");
}

int main(int argc, char **argv)
{
    GError *err = NULL;
    if (argc < 3) { fprintf(stderr, "usage: ipod-sync MOUNTPOINT FILE... | --list\n"); return 2; }
    Itdb_iTunesDB *db = itdb_parse(argv[1], &err);
    if (!db) { fprintf(stderr, "ipod-sync: cannot read the library: %s\n", err ? err->message : "?"); return 1; }
    /* The real Classic 6.5G writes ModelNumStr xB565. libgpod's model table
     * keys the Classic as B565, and an unknown model makes it refuse to write
     * the checksum. Read the device record explicitly so the model and the
     * checksum type are set before itdb_write; the volume's SysInfo itself is
     * restored by the caller and is never rewritten by this tool. */
    itdb_device_set_mountpoint(db->device, argv[1]);
    itdb_device_read_sysinfo(db->device);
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
