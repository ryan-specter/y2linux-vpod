/* Build a fresh libgpod (0.8.3) iTunesDB with one audio track on MOUNT.
 * usage: ra-newdb MOUNT SRC TITLE ARTIST
 * MOUNT must hold iPod_Control/Device/SysInfo and SysInfoExtended (DBVersion
 * 3 = hash58) and iPod_Control/Music. libgpod copies SRC into the Music tree,
 * assigns its id and path, writes the master playlist and checksums the DB. */
#include <gpod/itdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: %s MOUNT SRC TITLE ARTIST\n", argv[0]);
        return 2;
    }
    const char *mount = argv[1], *src = argv[2];
    struct stat st;
    if (stat(src, &st) != 0) { perror("stat"); return 1; }
    GError *err = NULL;
    Itdb_iTunesDB *db = itdb_new();
    Itdb_Device *dev = itdb_device_new();
    itdb_device_set_mountpoint(dev, mount);
    if (!itdb_device_read_sysinfo(dev))
        fprintf(stderr, "note: no SysInfo read from %s\n", mount);
    db->device = dev;
    if (getenv("ITDB_VERSION")) db->version = (guint32)strtoul(getenv("ITDB_VERSION"), NULL, 0);
    itdb_set_mountpoint(db, mount);
    Itdb_Playlist *mpl = itdb_playlist_new("iPod", FALSE);
    itdb_playlist_set_mpl(mpl);
    itdb_playlist_add(db, mpl, 0);
    Itdb_Track *t = itdb_track_new();
    t->title = g_strdup(argv[3]);
    t->artist = g_strdup(argv[4]);
    t->album = g_strdup("Reprise Rig");
    t->genre = g_strdup("Test");
    t->id = 1;
    t->track_nr = 1;
    t->tracks = 1;
    t->year = 2026;
    t->bitrate = 192;
    t->samplerate = 44100;
    t->tracklen = 45000;
    t->size = (guint32)st.st_size;
    t->mediatype = ITDB_MEDIATYPE_AUDIO;
    t->filetype = g_strdup("mp3");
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
