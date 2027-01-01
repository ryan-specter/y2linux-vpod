#define _GNU_SOURCE
/*
 * The movie the guest chose: the retail select names no file ("mp_selectplay
 * passthru:0 0"), so the identity comes from the guest's own disk reads. This
 * builds a virtual iPod disk with two movies, feeds the service the sectors
 * the guest reads when it resolves the path and opens one movie, and checks
 * that the host plays that file and not the first one on the tree. It also
 * checks the dispatch: the select only arms a wait, the guest's read starts
 * the decoder, mp_play replays the record at once, an old record is not a new
 * select's identity, a folder or music read is not a movie, the tagged
 * fallback, and the status clock. A second disk has a Music folder whose
 * entries span three clusters with the chosen movie's folder entry in the
 * third, and that folder (Extra) spans two clusters with the movie's own
 * entry in the second. A flat `ZZZ.m4v` in Music's own later cluster is what
 * the tagged fallback plays; the chosen movie two folders below Music is out
 * of the fallback's one-level reach, so only the guest's read can produce
 * it. A pre-select read still must not.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "media.c"
#include "vdisk.c"
#include "video.c"

void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b)
{
    (void)p; (void)w; (void)h; (void)s; (void)b;
}

static struct node *child(struct node *dir, const char *name)
{
    for (struct node *c = dir->child; c; c = c->next)
        if (!strcmp(c->name, name)) return c;
    return NULL;
}

static void mkdir_in(const char *parent, const char *name)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", parent, name);
    assert(mkdir(p, 0755) == 0);
}

static void put(const char *dir, const char *name)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb");
    assert(f != NULL);
    fputs("x", f);
    fclose(f);
}

/* the disk sector holding a folder's or file's first cluster */
static uint64_t cluster_lba(const struct node *n)
{
    return PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors +
           (uint64_t)(n->first - 2) * vd.spc;
}

/* the first FAT sector holding a cluster's chain entry */
static uint64_t fat_lba(uint32_t cluster)
{
    return PART_LBA + RESERVED + (uint64_t)(cluster * 4) / 512;
}

/* one disk read, as the IDE model would serve it to the guest, and what the
 * movie service sees of it */
static void feed(uint64_t lba)
{
    uint8_t b[512];
    vdisk_read(lba, 1, b);
    media_disk_read(lba, 1, b);
}

/* A sink that reports the guest repointed the Classic plane; the service must
 * stop the decoder instead of writing the frame into the new plane. */
static int plane_changed_sink(const uint8_t *p, int w, int h)
{
    (void)p; (void)w; (void)h;
    return 2;
}

/* A stand-in for podium-video: it writes the duration and one 1x1 RGB565
 * frame to the fifo, so the video service's dispatch can be checked without
 * libavcodec. */
static void write_helper(const char *base)
{
    char path[1200];
    snprintf(path, sizeof path, "%s/helper.sh", base);
    FILE *f = fopen(path, "w");
    assert(f != NULL);
    fputs("#!/bin/sh\n"
          "printf 'duration_ms=3000\\n' > \"$3\"\n"
          /* FRAME_MAGIC "IPV1", w=1, h=1, eight unused bytes, one pixel */
          "printf '\\111\\120\\126\\061\\001\\000\\001\\000\\000\\000\\000\\000\\000\\000\\000\\000\\377\\377' > \"$2\"\n",
          f);
    fclose(f);
    assert(chmod(path, 0755) == 0);
}

/* Wait for the fake decoder to deliver its frame (or end). */
static void pump(int times)
{
    for (int i = 0; i < times && video_active(); i++) {
        usleep(10000);
        video_poll();
    }
}

static int hook_on, hook_cleared;
static void test_host_hook(int on)
{
    hook_on = on;
    if (!on) hook_cleared++;
}

int main(void)
{
    char base[] = "/tmp/video-find.XXXXXX";
    assert(mkdtemp(base) != NULL);
    char disk[1200], ipod[1200], music[1200], f03[1200], f08[1200], fw[1200];
    char empty[1200], only[1200], deep[1200], deep_f03[1200];
    char helper[1200], out[1200];
    snprintf(disk, sizeof disk, "%s/disk", base);
    snprintf(empty, sizeof empty, "%s/empty", base);
    snprintf(only, sizeof only, "%s/only", base);
    snprintf(deep, sizeof deep, "%s/deep", base);
    snprintf(helper, sizeof helper, "%s/helper.sh", base);
    assert(mkdir(disk, 0755) == 0);
    assert(mkdir(empty, 0755) == 0);
    assert(mkdir(only, 0755) == 0);
    assert(mkdir(deep, 0755) == 0);
    snprintf(ipod, sizeof ipod, "%s/iPod_Control", disk);
    snprintf(music, sizeof music, "%s/Music", ipod);
    snprintf(f03, sizeof f03, "%s/F03", music);
    snprintf(f08, sizeof f08, "%s/F08", music);
    mkdir_in(disk, "iPod_Control");
    mkdir_in(ipod, "Music");
    mkdir_in(music, "F03");
    mkdir_in(music, "F08");
    put(f03, "HQSC.m4v");
    put(f08, "HQSE.m4v");
    put(f08, "song.mp3");
    snprintf(fw, sizeof fw, "%s/fw.bin", base);
    FILE *f = fopen(fw, "wb");
    assert(f != NULL);
    fputc(0, f);
    fclose(f);
    write_helper(base);

    struct vdisk_config cfg = { disk, fw, NULL, NULL, 64ull << 20, 0 };
    assert(vdisk_open(&cfg) == 0);
    struct node *ipod_n = child(vd.root, "iPod_Control");
    struct node *music_n = ipod_n ? child(ipod_n, "Music") : NULL;
    struct node *f03_n = music_n ? child(music_n, "F03") : NULL;
    struct node *f08_n = music_n ? child(music_n, "F08") : NULL;
    struct node *first = f03_n ? child(f03_n, "HQSC.m4v") : NULL;
    struct node *chosen = f08_n ? child(f08_n, "HQSE.m4v") : NULL;
    struct node *song = f08_n ? child(f08_n, "song.mp3") : NULL;
    assert(ipod_n && music_n && f03_n && f08_n && first && chosen && song);
    assert(strcmp(first->host, chosen->host) != 0);

    /* no media tree and no read: nothing to play */
    setenv("PODIUM_MEDIA", empty, 1);
    media_init();
    assert(media_serial() == 0);
    assert(media_file(out, sizeof out) < 0);

    /* the guest's own path lookup and open: the MBR, the volume's boot
     * sector, the root folder, the folders down to the movie, and finally
     * the movie's first cluster. PODIUM_MEDIA is the disk's volume root. */
    setenv("PODIUM_MEDIA", disk, 1);
    media_init();
    feed(0);                                                     /* MBR */
    feed(PART_LBA);                                              /* boot sector */
    feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors); /* root, cluster 2 */
    feed(cluster_lba(ipod_n));
    feed(cluster_lba(music_n));
    feed(cluster_lba(f08_n));
    assert(media_serial() == 0);                  /* a folder read is not a movie */
    assert(media_current(out, sizeof out) < 0);
    assert(media_track_serial() == 0);            /* nor is it a track */
    assert(media_track_path(out, sizeof out) < 0);
    feed(cluster_lba(chosen));
    assert(media_file(out, sizeof out) == 0);
    assert(strcmp(out, chosen->host) == 0);       /* the URL the host serves */
    assert(strcmp(out, first->host) != 0);
    assert(media_serial() > 0);                   /* the video service waits on this */
    assert(media_current(out, sizeof out) == 0 && strcmp(out, chosen->host) == 0);

    /* a repeat read of the chosen movie's first cluster is the guest opening
     * it again: the serial advances even though the path is unchanged, so a
     * select made before the repeat takes it as this select's identity (the
     * live row-4 step) */
    setenv("PODIUM_MEDIA", disk, 1);
    media_init();
    feed(0);
    feed(PART_LBA);
    feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors);
    feed(cluster_lba(ipod_n));
    feed(cluster_lba(music_n));
    feed(cluster_lba(f08_n));
    feed(cluster_lba(chosen));                    /* the first read: serial 1 */
    int s1 = media_serial();
    media_select("passthru:9 0");                 /* a select after it */
    feed(cluster_lba(chosen));                    /* the guest opens it again */
    assert(media_serial() > s1);
    assert(media_file(out, sizeof out) == 0);
    assert(strcmp(out, chosen->host) == 0);       /* the repeat is the identity */

    /* the music file's data in the same folder is not a movie */
    setenv("PODIUM_MEDIA", empty, 1);
    media_init();
    feed(0);
    feed(PART_LBA);
    feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors);
    feed(cluster_lba(ipod_n));
    feed(cluster_lba(music_n));
    feed(cluster_lba(f08_n));
    feed(cluster_lba(song));
    assert(media_file(out, sizeof out) < 0);
    /* the same read is the guest opening that track: its volume path and a
     * serial for the host's Now Playing metadata lookup, without touching the
     * movie identity */
    assert(media_track_serial() > 0);
    assert(media_track_path(out, sizeof out) == 0);
    assert(strcmp(out, "iPod_Control/Music/F08/song.mp3") == 0);
    assert(media_current(out, sizeof out) < 0 || strstr(out, ".mp3") == NULL);

    /* the tagged fallback: a guest that read no movie file gets the first
     * movie on the host's directory listing, here a flat one; the docs do not
     * promise which movie that is on the player, only that it is logged */
    put(only, "only.mp4");
    setenv("PODIUM_MEDIA", only, 1);
    media_init();
    assert(media_file(out, sizeof out) == 0);
    assert(strstr(out, "/only.mp4") != NULL);

    /* the fallback also looks one folder deep (iPod_Control/Music/F03) */
    snprintf(deep_f03, sizeof deep_f03, "%s/F03", deep);
    mkdir_in(deep, "F03");
    put(deep_f03, "HQSC.m4v");
    setenv("PODIUM_MEDIA", deep, 1);
    media_init();
    assert(media_file(out, sizeof out) == 0);
    assert(strstr(out, "/F03/HQSC.m4v") != NULL);

    /* ---- the dispatch: the select arms a wait, the guest's read starts it ---- */
    setenv("PODIUM_MEDIA", disk, 1);
    setenv("PODIUM_VIDEO", helper, 1);
    setenv("RUNNER_TMP", base, 1);
    media_init();
    video_stop();
    feed(0);
    feed(PART_LBA);
    feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors);
    feed(cluster_lba(ipod_n));
    feed(cluster_lba(music_n));
    feed(cluster_lba(f08_n));
    video_select("passthru:0 0");
    video_start();
    assert(!video_active());                      /* the select alone plays nothing */
    video_poll();
    assert(!video_active());
    feed(cluster_lba(chosen));                    /* the guest opens its movie */
    video_poll();                                 /* the read: decode_start */
    assert(video_active());
    assert(strstr(g_file, "iPod_Control/Music/F08/HQSE.m4v") != NULL);
    pump(100);
    assert(video_frames() >= 1);                  /* the frame reached the app */
    assert(video_duration_ms() == 3000);          /* the helper's meta */
    video_stop();

    /* ---- mp_play replays the record at once, without the select's wait ---- */
    assert(video_play() == 0);
    assert(video_active());
    assert(strstr(g_file, "iPod_Control/Music/F08/HQSE.m4v") != NULL);
    video_stop();

    /* ---- an old record is not this select's identity ----
     * The guest read F08, then a later select (passthru:1) has no read of its
     * own: the service must use the tagged fallback (the only.mp4 here, so the
     * assertion cannot confuse it with F08), not play F08 again. */
    setenv("PODIUM_MEDIA", only, 1);
    media_init();
    feed(0);
    feed(PART_LBA);
    feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors);
    feed(cluster_lba(ipod_n));
    feed(cluster_lba(music_n));
    feed(cluster_lba(f08_n));
    feed(cluster_lba(chosen));                    /* the old record: serial 1 */
    video_select("passthru:1 0");                 /* this select is at serial 1 */
    video_start();
    g_pending_at -= PENDING_MS;                   /* the wait ends with no read */
    video_poll();
    assert(video_active());
    assert(strstr(g_file, "F08/HQSE.m4v") == NULL);   /* not the stale record */
    assert(strstr(g_file, "/only.mp4") != NULL);      /* the tagged fallback */
    video_stop();

    /* At the end of the film the status clock reports the full duration and
     * does not keep running past it; an idle service reports zero. */
    g_duration = 1133;
    g_eof = 1;
    assert(video_elapsed_ms() == 1133);
    g_eof = 0;
    assert(video_elapsed_ms() == 0);

    /* a clock past the duration is clamped to it, not wrapped */
    g_duration = 1133;
    g_active = 1;
    g_started = now_ms() - 5000;
    g_paused = 0;
    g_paused_total = 0;
    assert(video_elapsed_ms() == 1133);
    g_active = 0;

    /* ---- a Music folder that spans several clusters ----
     * 31 filler files and the F08 folder make 34 entries in Music: three
     * 512-byte clusters, with F08's own entry in the third; Extra has 14
     * fillers so the movie's own entry lands in its second cluster. The
     * chosen movie sits two folders below Music (F08/Extra), where the
     * one-level fallback cannot reach it: without the guest's read the
     * fallback plays the flat ZZZ.m4v instead. The guest follows each chain
     * by reading the folder's FAT sector. */
    char disk2[1200], ipod2[1200], music2[1200], f08b[1200], extra2[1200];
    snprintf(disk2, sizeof disk2, "%s/disk2", base);
    assert(mkdir(disk2, 0755) == 0);
    snprintf(ipod2, sizeof ipod2, "%s/iPod_Control", disk2);
    snprintf(music2, sizeof music2, "%s/Music", ipod2);
    snprintf(f08b, sizeof f08b, "%s/F08", music2);
    snprintf(extra2, sizeof extra2, "%s/Extra", f08b);
    mkdir_in(disk2, "iPod_Control");
    mkdir_in(ipod2, "Music");
    mkdir_in(music2, "F08");
    mkdir_in(f08b, "Extra");
    put(extra2, "HQSE.m4v");
    for (int i = 0; i < 14; i++) {                 /* push the movie's entry to Extra's second cluster */
        char name[8];
        snprintf(name, sizeof name, "B%02d", i);
        put(extra2, name);
    }
    for (int i = 0; i < 31; i++) {
        char name[8];
        snprintf(name, sizeof name, "A%02d", i);
        put(music2, name);
    }
    put(music2, "ZZZ.m4v");                        /* a flat movie in Music's own later cluster */
    struct vdisk_config cfg2 = { disk2, fw, NULL, NULL, 64ull << 20, 0 };
    assert(vdisk_open(&cfg2) == 0);
    struct node *ip2 = child(vd.root, "iPod_Control");
    struct node *mu2 = ip2 ? child(ip2, "Music") : NULL;
    struct node *fa2 = mu2 ? child(mu2, "F08") : NULL;
    struct node *ex2 = fa2 ? child(fa2, "Extra") : NULL;
    struct node *mv2 = ex2 ? child(ex2, "HQSE.m4v") : NULL;
    struct node *flat = mu2 ? child(mu2, "ZZZ.m4v") : NULL;
    assert(ip2 && mu2 && fa2 && ex2 && mv2 && flat);
    assert(mu2->nclusters >= 2);
    size_t f08_at = 0;
    while (f08_at + 32 <= (size_t)mu2->nclusters * 512 &&
           memcmp(mu2->dir + f08_at, "F08", 3) != 0)
        f08_at += 32;
    assert(f08_at + 32 <= (size_t)mu2->nclusters * 512);
    assert(f08_at >= 512);           /* F08's entry is not in the first cluster */
    assert(ex2->nclusters >= 2);
    size_t mv_at = 0;
    while (mv_at + 32 <= (size_t)ex2->nclusters * 512 &&
           memcmp(ex2->dir + mv_at, "HQSE", 4) != 0)
        mv_at += 32;
    assert(mv_at + 32 <= (size_t)ex2->nclusters * 512);
    assert(mv_at >= 512);            /* the movie's own entry is in Extra's second cluster */
    size_t flat_at = 0;
    while (flat_at + 32 <= (size_t)mu2->nclusters * 512 &&
           memcmp(mu2->dir + flat_at, "ZZZ", 3) != 0)
        flat_at += 32;
    assert(flat_at + 32 <= (size_t)mu2->nclusters * 512);
    assert(flat_at >= 512);          /* a movie entry in Music's own later cluster */

    setenv("PODIUM_MEDIA", disk2, 1);
    media_init();
    feed(0);
    feed(PART_LBA);
    feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors); /* root */
    feed(cluster_lba(ip2));
    feed(cluster_lba(mu2));                     /* the first cluster only */
    int dirs_before = m.ndirs;
    assert(m.nmovies == 0);                     /* the parser has seen no movie entry */
    /* the tagged fallback plays the flat ZZZ.m4v whenever the guest has not
       read a movie, but not the deep chosen one */
    assert(media_file(out, sizeof out) == 0 && strstr(out, "ZZZ.m4v"));
    feed(fat_lba(mu2->first));                  /* the guest follows the chain */
    feed(cluster_lba(mu2) + 1);
    assert(m.nmovies == 0);
    feed(cluster_lba(mu2) + 2);                 /* F08's and ZZZ.m4v's entries */
    assert(m.ndirs == dirs_before + 1);         /* learned from the later cluster */
    assert(m.nmovies >= 1);                     /* the flat movie, same cluster */
    feed(cluster_lba(fa2));                     /* F08: Extra's entry */
    feed(cluster_lba(ex2));                     /* Extra, first cluster: fillers only */
    assert(media_file(out, sizeof out) == 0 && strstr(out, "ZZZ.m4v"));
    feed(fat_lba(ex2->first));                  /* Extra's chain entry */
    feed(cluster_lba(ex2) + 1);                 /* the movie's own entry is here */
    assert(media_file(out, sizeof out) == 0 && strstr(out, "ZZZ.m4v")); /* learned, not read */
    feed(cluster_lba(mv2));                     /* the guest opens the chosen movie */
    assert(media_file(out, sizeof out) == 0);
    assert(strcmp(out, mv2->host) == 0);        /* the guest's read beats the fallback */

    /* a read from before the select is not this select's identity; with no
     * fallback movie reachable, the service reports none until the guest
     * reads the chosen movie again after the select */
    media_init();
    feed(0);
    feed(PART_LBA);
    feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors);
    feed(cluster_lba(ip2));
    feed(cluster_lba(mu2));
    feed(fat_lba(mu2->first) + vd.fat_sectors); /* the second FAT copy */
    feed(cluster_lba(mu2) + 1);
    feed(cluster_lba(mu2) + 2);
    feed(cluster_lba(fa2));
    feed(cluster_lba(ex2));
    feed(fat_lba(ex2->first) + vd.fat_sectors);
    feed(cluster_lba(ex2) + 1);
    feed(cluster_lba(mv2));                     /* the old read: serial 1 */
    media_select("passthru:12 0");               /* this select is at serial 1 */
    assert(media_file(out, sizeof out) == 0);
    assert(strstr(out, "ZZZ.m4v") != NULL);     /* the stale read is not this select */
    assert(strcmp(out, mv2->host) != 0);
    feed(cluster_lba(mv2));                     /* the guest opens it now */
    assert(media_file(out, sizeof out) == 0);
    assert(strcmp(out, mv2->host) == 0);

    /* ---- Classic plane lifecycle: a menu backdrop plane must not start the
     * last scanned movie; a fresh movie read starts it; leaving the player
     * stops it promptly and a later menu plane does not restart it. ---- */
    {
        char hold[1200];
        snprintf(hold, sizeof hold, "%s/hold.sh", base);
        FILE *hf = fopen(hold, "w");
        assert(hf != NULL);
        fputs("#!/bin/sh\n"
              "printf 'duration_ms=3000\\n' > \"$3\"\n"
              "exec sleep 30\n", hf);
        fclose(hf);
        assert(chmod(hold, 0755) == 0);
        setenv("PODIUM_VIDEO", hold, 1);
        media_init();
        feed(0);
        feed(PART_LBA);
        feed(PART_LBA + RESERVED + (uint64_t)NFATS * vd.fat_sectors);
        feed(cluster_lba(ip2));
        feed(cluster_lba(mu2));
        feed(fat_lba(mu2->first));
        feed(cluster_lba(mu2) + 1);
        feed(cluster_lba(mu2) + 2);
        feed(cluster_lba(fa2));
        feed(cluster_lba(ex2));
        feed(fat_lba(ex2->first));
        feed(cluster_lba(ex2) + 1);
        video_stop();
        g_classic_serial = -1;
        g_classic_read_at = 0;
        g_classic_read_serial = 0;
        g_classic_started_serial = 0;
        g_plane_lost_at = 0;
        g_dsp_jobs = 0;
        g_dsp_job_at = 0;

        /* A library scan read happened while the plane was down. Raising a
         * menu backdrop plane later must not play that film. */
        feed(cluster_lba(mv2));
        video_classic_tick(0, 1, 0);
        assert(!video_active());
        g_classic_read_at -= CLASSIC_START_WINDOW_MS + 1000;
        video_classic_tick(1, 1, 0);
        assert(!video_active());

        /* The guest opens the movie while its plane is already up. */
        feed(cluster_lba(mv2));
        video_classic_tick(1, 1, 0);
        assert(video_active());
        assert(strcmp(g_file, mv2->host) == 0);
        video_stop();

        /* A read just before the plane rises starts within the short window. */
        feed(cluster_lba(mv2));
        video_classic_tick(0, 1, 0);
        assert(!video_active());
        video_classic_tick(1, 1, 0);
        assert(video_active());

        /* Leaving drops the plane: stop after the short grace, not a second. */
        video_classic_tick(0, 1, 0);
        assert(video_active());
        g_plane_lost_at -= CLASSIC_PLANE_LOST_MS + 100;
        video_classic_tick(0, 1, 0);
        assert(!video_active());

        /* Navigating into a pane backdrop after leaving must not restart the
         * film from media_current with no fresh read. */
        video_classic_tick(1, 1, 0);
        assert(!video_active());

        /* A fresh read of the movie is a new play and starts again. */
        feed(cluster_lba(mv2));
        video_classic_tick(1, 1, 0);
        assert(video_active());

        /* A plane with no host frame (Ken Burns art replacing the movie plane)
         * while the audio jobs stop means the guest left the player: stop. */
        video_classic_tick(1, 0, 0);
        g_started -= 2000;
        g_started_wall -= 2000;
        g_dsp_job_at -= 1000;
        video_classic_tick(1, 0, 0);
        assert(!video_active());

        /* A valid movie plane with stopped audio jobs is the pause key:
         * keep the picture paused, not stopped. */
        feed(cluster_lba(mv2));
        video_classic_tick(1, 1, 7);
        assert(video_active() && !video_paused());
        g_started -= 2000;
        g_started_wall -= 2000;
        g_dsp_job_at -= 1000;
        video_classic_tick(1, 1, 7);
        assert(video_active() && video_paused());
        video_stop();

        /* A sink reporting a repointed Classic plane stops the decoder at
         * once instead of writing a movie frame into the new buffer. */
        char slow[1200];
        snprintf(slow, sizeof slow, "%s/slow.sh", base);
        FILE *sf = fopen(slow, "w");
        assert(sf != NULL);
        fputs("#!/bin/sh\n"
              "sleep 0.05\n"
              "printf '\\111\\120\\126\\061\\001\\000\\001\\000\\000\\000\\000\\000\\000\\000\\000\\000\\377\\377' > \"$2\"\n",
              sf);
        fclose(sf);
        assert(chmod(slow, 0755) == 0);
        setenv("PODIUM_VIDEO", slow, 1);
        video_set_sink(plane_changed_sink);
        feed(cluster_lba(mv2));
        video_classic_tick(1, 1, 0);
        assert(video_active());
        pump(100);
        assert(!video_active());
        video_set_sink(NULL);

        /* Seeking keeps host plane ownership; a deferred audio-sync target
         * survives a tick where the guest plane is between buffers. */
        char seekhold[1200];
        snprintf(seekhold, sizeof seekhold, "%s/seekhold.sh", base);
        FILE *shf = fopen(seekhold, "w");
        assert(shf != NULL);
        fputs("#!/bin/sh\n"
              "printf 'duration_ms=60000\\n' > \"$3\"\n"
              "while true; do\n"
              "  printf '\\111\\120\\126\\061\\001\\000\\001\\000\\000\\000\\000\\000\\000\\000\\000\\000\\377\\377' > \"$2\"\n"
              "  sleep 0.2\n"
              "done\n", shf);
        fclose(shf);
        assert(chmod(seekhold, 0755) == 0);
        setenv("PODIUM_VIDEO", seekhold, 1);
        video_stop();
        video_set_host_hook(test_host_hook);
        hook_on = hook_cleared = 0;
        feed(cluster_lba(mv2));
        video_classic_tick(1, 1, 0);
        assert(video_active());
        assert(hook_on == 1);
        hook_cleared = 0;
        assert(video_seek(5000) == 0);
        assert(hook_cleared == 0 && hook_on == 1);
        /* Seek backdates the film clock; the 1.5 s grace must still be wall time. */
        video_classic_tick(1, 0, 0);
        assert(video_active());
        video_stop();
        assert(hook_cleared == 1 && hook_on == 0);
        g_sync_target_ms = 5000;
        g_active = 1;
        g_pid = -1;
        video_classic_tick(0, 1, 0);
        assert(g_sync_target_ms == 5000);
        g_sync_target_ms = -1;
        video_set_host_hook(NULL);
    }

    /* A BPB with 4096-byte FAT sectors scales to the 512-byte disk sectors
     * the guest's ATA reads and the media cache use. */
    {
        uint8_t mbr[512] = {0}, bpb[512] = {0};
        media_init();
        mbr[446 + 16 + 4] = 0x0b;
        mbr[446 + 16 + 8] = 0x00;
        mbr[446 + 16 + 9] = 0x80;       /* partition start = 32768 */
        media_disk_read(0, 1, mbr);
        bpb[11] = 0x00; bpb[12] = 0x10; /* BytsPerSec = 4096 */
        bpb[13] = 1;                    /* spc = 1 logical sector */
        bpb[14] = 32;                   /* reserved = 32 logical sectors */
        bpb[16] = 2;                    /* two FATs */
        bpb[36] = 75;                   /* FATSz32 = 75 logical sectors */
        bpb[44] = 2;                    /* root cluster */
        bpb[510] = 0x55; bpb[511] = 0xaa;
        media_disk_read(PART_LBA, 1, bpb);
        assert(m.bpb);
        assert(m.spc == 8);
        assert(m.reserved == 256);
        assert(m.fat_size == 600);
        assert(m.data_start == 1456);
    }

    vdisk_close();
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "rm -rf %s", base);
    assert(system(cmd) == 0);
    puts("test-video-find: ok");
    return 0;
}
