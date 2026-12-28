/*
 * podium-msc - Userspace USB Bulk-Only Mass Storage (FunctionFS) daemon.
 *
 * Replaces the kernel mass-storage gadget when presenting an iPod or multi-LUN
 * USB drive from Y2Linux. Answering SCSI INQUIRY EVPD pages in userspace lets
 * the device serve Apple Checkpoint pages (0xC0 and 0xC2+) to Finder, iTunes,
 * and Apple Devices on Windows, dynamically switch between single-LUN iPod
 * mode and dual-LUN (vPod Media + Y2Linux microSD) disk mode, and reflect media
 * eject state back to podium-usbd.
 *
 * FunctionFS layout mounted at --ffs:
 *   ep0  Control endpoint (BOT Get Max LUN = 0xFE, Mass Storage Reset = 0xFF)
 *   ep1  Bulk IN  (64B FS / 512B HS)
 *   ep2  Bulk OUT (64B FS / 512B HS)
 *
 * Build with -DPODIUM_MSC_TEST to omit main() and expose scsi_exec_cmd() and
 * scsi_parse_lun() for host unit tests.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include <ctype.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/fs.h>
#include <linux/types.h>
#include <linux/usb/ch9.h>
#include <linux/usb/functionfs.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include "checkpoint-classic.h"
#include "fwguard.h"
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* USB Bulk-Only Transport (BOT) constants from USB Mass Storage Class 1.0 */
#define BOT_CLASS_CODE          0x08
#define BOT_SUBCLASS_SCSI       0x06
#define BOT_PROTOCOL_BULK_ONLY  0x50
#define BOT_REQ_RESET           0xFF
#define BOT_REQ_GET_MAX_LUN     0xFE

#define BOT_CBW_SIGNATURE       0x43425355U /* "USBC" little-endian */
#define BOT_CSW_SIGNATURE       0x53425355U /* "USBS" little-endian */
#define BOT_CBW_SIZE            31U
#define BOT_CSW_SIZE            13U
#define BOT_CBW_FLAG_IN         0x80U

#define BOT_CSW_GOOD            0x00U
#define BOT_CSW_FAIL            0x01U
#define BOT_CSW_PHASE_ERROR     0x02U

/* SCSI opcodes implemented by podium-msc */
#define SCSI_TEST_UNIT_READY    0x00U
#define SCSI_REQUEST_SENSE      0x03U
#define SCSI_READ_6             0x08U
#define SCSI_WRITE_6            0x0AU
#define SCSI_INQUIRY            0x12U
#define SCSI_MODE_SELECT_6      0x15U
#define SCSI_MODE_SENSE_6       0x1AU
#define SCSI_START_STOP_UNIT    0x1BU
#define SCSI_PREVENT_ALLOW      0x1EU
#define SCSI_READ_FMT_CAPS      0x23U
#define SCSI_READ_CAPACITY_10   0x25U
#define SCSI_READ_10            0x28U
#define SCSI_WRITE_10           0x2AU
#define SCSI_WRITE_VERIFY_10    0x2EU
#define SCSI_VERIFY_10          0x2FU
#define SCSI_SYNCHRONIZE_CACHE  0x35U
#define SCSI_MODE_SELECT_10     0x55U
#define SCSI_MODE_SENSE_10      0x5AU
#define SCSI_READ_16            0x88U
#define SCSI_WRITE_16           0x8AU
#define SCSI_SERVICE_ACTION_IN  0x9EU
#define SCSI_ATA_PASS_THROUGH_12 0xA1U
#define SCSI_ATA_PASS_THROUGH_16 0x85U

/* ATA commands a sync host may send through SAT for drive health. */
#define ATA_IDENTIFY_DEVICE     0xECU
#define ATA_SMART               0xB0U
#define ATA_SMART_READ_DATA     0xD0U
#define ATA_SMART_READ_LOG      0xD5U
#define ATA_SMART_RETURN_STATUS 0xDAU
#define ATA_SMART_EXEC_OFFLINE  0xD4U

/* SCSI Sense Keys and ASC/ASCQ pairs */
#define SK_NO_SENSE             0x00U
#define SK_NOT_READY            0x02U
#define SK_MEDIUM_ERROR         0x03U
#define SK_ILLEGAL_REQUEST      0x05U
#define SK_UNIT_ATTENTION       0x06U
#define SK_DATA_PROTECT         0x07U

#define ASC_MEDIUM_NOT_PRESENT  0x3AU
#define ASC_INVALID_COMMAND     0x20U
#define ASC_INVALID_FIELD_CDB   0x24U
#define ASC_INVALID_LUN         0x25U
#define ASC_LBA_OUT_OF_RANGE    0x21U
#define ASC_WRITE_PROTECTED     0x27U
#define ASC_MEDIUM_CHANGED      0x28U
#define ASC_READ_ERROR          0x11U
#define ASC_WRITE_ERROR         0x0CU

/*
 * Apple Checkpoint EVPD protocol layout:
 * Page 0xC0 lists supported checkpoint page codes >= 0xC2 (up to 62 pages).
 * Host utilities allocate 255 bytes (0xFF) per page read and require header[3]
 * (payload byte length) < 0xFC, leaving a clean maximum of 248 bytes per page.
 */
#define CHECKPOINT_PAGE_DIR     0xC0U
#define CHECKPOINT_PAGE_FIRST   0xC2U
#define CHECKPOINT_PAGE_CHUNK   248U
#define CHECKPOINT_MAX_PAGES    62U
#define CHECKPOINT_MAX_BYTES    (CHECKPOINT_PAGE_CHUNK * CHECKPOINT_MAX_PAGES)

#define MSC_MAX_LUNS            4
#define MSC_SECTOR_SIZE         512U
#define MSC_IO_BUF_SIZE         (128U * 1024U)
#define MSC_LOG_MAX_BYTES       (256U * 1024U)

/* Transfer direction derived for the active SCSI command */
typedef enum {
    DIR_NONE = 0,
    DIR_IN   = 1,
    DIR_OUT  = 2
} msc_dir_t;

/* Backing storage and SCSI identity for one LUN */
typedef struct {
    char     path[PATH_MAX];
    char     vendor[9];
    char     product[17];
    char     rev[5];
    int      fd;
    uint64_t offset;       /* byte offset of this LUN's range in path */
    uint64_t range_size;   /* exported bytes: the volume, or the whole path */
    uint64_t sector_size;  /* logical block size reported to the host */
    uint64_t num_blocks;
    int      is_ipod;
    int      read_only;
    /* Sectors of an on-disk firmware partition. Host writes here are refused
     * so a disk erase can replace the media volume without erasing the OS. */
    uint64_t protect_start;
    uint64_t protect_blocks;
    int      ejected;
    int      prevented;
    /* 1 when the volume's iTunesPrefs allows a host to mount it. Unknown
     * (an HFS+ image, or no prefs file) stays 1, as a real iPod does. */
    int      disk_use;
    uint8_t  sense_key;
    uint8_t  sense_asc;
    uint8_t  sense_ascq;
} msc_lun_t;

/* Complete daemon configuration, LUN array, and Checkpoint cache */
typedef struct {
    char      ffs_dir[PATH_MAX];
    char      state_dir[PATH_MAX];
    char      log_path[PATH_MAX];
    char      vendor[9];
    char      product[17];
    char      rev[5];
    char      serial[64];
    char      guid[64];
    char      checkpoint_path[PATH_MAX];
    uint8_t   checkpoint[CHECKPOINT_MAX_BYTES];
    size_t    checkpoint_len;
    msc_lun_t luns[MSC_MAX_LUNS];
    int       num_luns;

    pthread_mutex_t lock;
    volatile sig_atomic_t stop;
    volatile sig_atomic_t reload_checkpoint;
    int       ep0_fd;
    int       ep_in_fd;
    int       ep_out_fd;
    int       usb_online;
    uint32_t  usb_reset_gen;
    uint16_t  max_packet;
} msc_ctx_t;

/* FunctionFS v2 descriptors packed without compiler padding */
struct __attribute__((packed)) msc_ffs_descs {
    struct usb_functionfs_descs_head_v2 head;
    __le32 fs_count;
    __le32 hs_count;
    struct {
        struct usb_interface_descriptor intf;
        struct usb_endpoint_descriptor_no_audio ep_in;
        struct usb_endpoint_descriptor_no_audio ep_out;
    } fs_descs;
    struct {
        struct usb_interface_descriptor intf;
        struct usb_endpoint_descriptor_no_audio ep_in;
        struct usb_endpoint_descriptor_no_audio ep_out;
    } hs_descs;
};

/* FunctionFS v2 strings table. The inner language record must be packed too:
 * without it the compiler rounds the 2-byte language code plus the 11-byte
 * NUL-terminated "Apple iPod" up to 14 bytes, and the kernel rejects the
 * table because one padding byte is left after the last string (EINVAL).
 * The exact layout is 16-byte header, 2-byte language code, 11-byte string:
 * 29 bytes, no padding. */
struct __attribute__((packed)) msc_ffs_strings {
    struct usb_functionfs_strings_head head;
    struct {
        __le16 code;
        char str1[11];
    } __attribute__((packed)) lang0;
};

#ifndef PODIUM_MSC_TEST
static msc_ctx_t g_msc;
#endif

/* Big-endian and little-endian integer codecs */
static inline uint16_t be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static inline uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline uint64_t be64(const uint8_t *p) {
    return ((uint64_t)be32(p) << 32) | (uint64_t)be32(p + 4);
}

static inline uint32_t le32_rd(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static inline void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static inline void put_be64(uint8_t *p, uint64_t v) {
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

static inline void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/*
 * Copy an ASCII field into a fixed-width buffer right-padded with spaces
 * and NUL-terminated for convenience.
 */
static void copy_padded(char *dst, size_t width, const char *src) {
    size_t len = src ? strlen(src) : 0;
    if (len > width) len = width;
    memset(dst, ' ', width);
    if (len > 0) memcpy(dst, src, len);
    dst[width] = '\0';
}

/*
 * Append a timestamped diagnostic message to log_path, rotating to a single
 * .prev file when log_path exceeds MSC_LOG_MAX_BYTES.
 */
static void msc_log(const msc_ctx_t *ctx, const char *fmt, ...) {
    if (!ctx || !ctx->log_path[0]) return;
    struct stat st;
    if (stat(ctx->log_path, &st) == 0 && st.st_size > (off_t)MSC_LOG_MAX_BYTES) {
        char prev[PATH_MAX + 8];
        snprintf(prev, sizeof(prev), "%s.prev", ctx->log_path);
        (void)rename(ctx->log_path, prev);
    }
    FILE *fp = fopen(ctx->log_path, "a");
    if (!fp) return;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    fprintf(fp, "%ld.%03ld ", (long)ts.tv_sec, ts.tv_nsec / 1000000L);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
}

/* Write a small ASCII value atomically (via temp file) into state_dir/name. */
static void state_write(const msc_ctx_t *ctx, const char *name, const char *val) {
    if (!ctx->state_dir[0]) return;
    char tmp[PATH_MAX + 80], dst[PATH_MAX + 80];
    snprintf(tmp, sizeof(tmp), "%s/.%s.tmp", ctx->state_dir, name);
    snprintf(dst, sizeof(dst), "%s/%s", ctx->state_dir, name);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    size_t n = strlen(val);
    ssize_t w = write(fd, val, n);
    (void)w;
    close(fd);
    (void)rename(tmp, dst);
}

/* Update or remove state_dir/ejected-lunN based on lun->ejected. */
static void state_sync_eject(const msc_ctx_t *ctx, int lun_idx) {
    if (!ctx->state_dir[0]) return;
    char name[64], dst[PATH_MAX + 80];
    snprintf(name, sizeof(name), "ejected-lun%d", lun_idx);
    snprintf(dst, sizeof(dst), "%s/%s", ctx->state_dir, name);
    if (ctx->luns[lun_idx].ejected) {
        state_write(ctx, name, "1\n");
    } else {
        (void)unlink(dst);
    }
}

#ifndef PODIUM_MSC_TEST
/* Record monotonic/wall timestamp in state_dir/last-io after block I/O. */
static void state_touch_io(const msc_ctx_t *ctx) {
    char buf[48];
    snprintf(buf, sizeof(buf), "%ld\n", (long)time(NULL));
    state_write(ctx, "last-io", buf);
}
#endif

/* Record SCSI sense tuple on a LUN and return 1 (SCSI Check Condition). */
static int set_sense(msc_lun_t *lun, uint8_t sk, uint8_t asc, uint8_t ascq) {
    lun->sense_key = sk;
    lun->sense_asc = asc;
    lun->sense_ascq = ascq;
    return 1;
}

static void clear_sense(msc_lun_t *lun) {
    lun->sense_key = SK_NO_SENSE;
    lun->sense_asc = 0;
    lun->sense_ascq = 0;
}

static ssize_t image_pread_all(int fd, void *buf, size_t count, uint64_t off);
static size_t checkpoint_page_count(const msc_ctx_t *ctx);

/* Find a scalar string/integer value for top-level XML key in a NUL-terminated
 * checkpoint.  Returns 1 and fills the byte span of the value text. */
static int ckpt_value_span(const char *xml, const char *key,
                           size_t *vstart, size_t *vend,
                           char *tag, size_t tagcap) {
    char pat[96];
    snprintf(pat, sizeof(pat), "<key>%s</key>", key);
    const char *k = strstr(xml, pat);
    if (!k) return 0;
    const char *p = k + strlen(pat);
    const char *nkey = strstr(p, "<key>");
    const char *os = strstr(p, "<string>");
    const char *oi = strstr(p, "<integer>");
    const char *o = NULL;
    const char *tag_name = NULL;
    if (os && (!nkey || os < nkey) && (!oi || os < oi)) { o = os; tag_name = "string"; }
    else if (oi && (!nkey || oi < nkey)) { o = oi; tag_name = "integer"; }
    else return 0;
    char close[16];
    snprintf(close, sizeof(close), "</%s>", tag_name);
    const char *v = o + strlen(tag_name) + 2;
    const char *e = strstr(v, close);
    if (!e) return 0;
    *vstart = (size_t)(v - xml);
    *vend = (size_t)(e - xml);
    if (tag && tagcap) snprintf(tag, tagcap, "%s", tag_name);
    return 1;
}

/* Replace a scalar value in xml with text[0..len), if the key exists with the
 * same scalar tag.  Returns 1 when changed. */
static int ckpt_set_text(char *xml, size_t *xmllen, size_t cap,
                         const char *key, const char *text, size_t len) {
    size_t vs, ve;
    char tag[16];
    if (!ckpt_value_span(xml, key, &vs, &ve, tag, sizeof(tag))) return 0;
    size_t tail = *xmllen - ve;
    size_t nlen = vs + len + tail;
    if (nlen >= cap) return 0;
    char *tmp = malloc(cap);
    if (!tmp) return 0;
    memcpy(tmp, xml, vs);
    memcpy(tmp + vs, text, len);
    memcpy(tmp + vs + len, xml + ve, tail);
    memcpy(xml, tmp, nlen);
    free(tmp);
    *xmllen = nlen;
    return 1;
}

/* True when the first iPod LUN's backing volume starts with an HFS+ header at
 * +1024; FAT32 is the fallback.  Used only when the short Checkpoint omitted
 * VolumeFormat (the captured 3115-byte identity file does). */
static int ckpt_lun_is_hfs(msc_ctx_t *ctx) {
    for (int i = 0; i < ctx->num_luns; i++) {
        msc_lun_t *lun = &ctx->luns[i];
        if (!lun->is_ipod || lun->fd < 0) continue;
        uint8_t b[512];
        if (image_pread_all(lun->fd, b, sizeof(b), lun->offset + 1024) == (ssize_t)sizeof(b) &&
            (memcmp(b, "H+", 2) == 0 || memcmp(b, "HX", 2) == 0))
            return 1;
        if (image_pread_all(lun->fd, b, sizeof(b), lun->offset) == (ssize_t)sizeof(b) &&
            memcmp(b + 0x52, "FAT32", 5) == 0)
            return 0;
    }
    return 0;
}

/* macOS AMPDevicesAgent authenticates a Classic through the SCSI Checkpoint
 * (EVPD 0xC0/0xC2+).  The 3115-byte captured SysInfoExtended carries identity
 * fields only; without AudioCodecs and the rest, AMPDevicesAgent logs
 * "audioCodecInfo->codecType != kUnknownDeviceAudioCodecType" and
 * "RegisterIPodDevice failed (1138)", so Finder/Music never offers to sync in
 * Alternative USB mode even though the volume mounts.  Serve the full 2.0.5
 * Classic record the RepriseOS guest itself returns, with the active
 * identity and volume format patched in from the short file. */
static int checkpoint_expand_classic(msc_ctx_t *ctx) {
    if (ctx->checkpoint_len == 0) return 0;
    char *shortxml = malloc(ctx->checkpoint_len + 1);
    if (!shortxml) return 0;
    memcpy(shortxml, ctx->checkpoint, ctx->checkpoint_len);
    shortxml[ctx->checkpoint_len] = '\0';
    int short_is_full = strstr(shortxml, "<key>AudioCodecs</key>") != NULL;
    int classic = strstr(shortxml, "iPod Classic") != NULL &&
                  strstr(shortxml, "<key>FamilyID</key>") != NULL;
    if (short_is_full || !classic) { free(shortxml); return 0; }

    size_t len = strlen(CHECKPOINT_CLASSIC_TEMPLATE);
    if (len >= CHECKPOINT_MAX_BYTES) { free(shortxml); return 0; }
    char *full = malloc(CHECKPOINT_MAX_BYTES);
    if (!full) { free(shortxml); return 0; }
    memcpy(full, CHECKPOINT_CLASSIC_TEMPLATE, len + 1);

    static const char *const keys[] = {
        "SerialNumber", "FireWireGUID", "FamilyID", "UpdaterFamilyID",
        "VisibleBuildID", "FireWireVersion", "ModelNumStr",
        "usb_vid", "usb_pid", "VolumeFormat",
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        size_t s, e;
        char stag[16], ttag[16];
        if (!ckpt_value_span(shortxml, keys[i], &s, &e, stag, sizeof(stag))) continue;
        size_t ts, te;
        if (!ckpt_value_span(full, keys[i], &ts, &te, ttag, sizeof(ttag))) continue;
        if (strcmp(stag, ttag) != 0) continue;
        ckpt_set_text(full, &len, CHECKPOINT_MAX_BYTES, keys[i], shortxml + s, e - s);
    }
    /* VolumeFormat is not in the captured short file. */
    if (!strstr(shortxml, "<key>VolumeFormat</key>")) {
        const char *fmt = ckpt_lun_is_hfs(ctx) ? "HFS+" : "FAT32";
        ckpt_set_text(full, &len, CHECKPOINT_MAX_BYTES, "VolumeFormat", fmt, strlen(fmt));
    }
    if (len >= CHECKPOINT_MAX_BYTES) { free(full); free(shortxml); return 0; }
    memcpy(ctx->checkpoint, full, len);
    ctx->checkpoint_len = len;
    msc_log(ctx, "expanded Classic checkpoint to full SysInfoExtended (%zu bytes, %zu pages)",
            len, checkpoint_page_count(ctx));
    free(full);
    free(shortxml);
    return 1;
}

/* Load or reload the Apple Checkpoint SysInfoExtended XML file into RAM. */
static void load_checkpoint(msc_ctx_t *ctx) {
    if (!ctx->checkpoint_path[0]) {
        ctx->checkpoint_len = 0;
        return;
    }
    int fd = open(ctx->checkpoint_path, O_RDONLY);
    if (fd < 0) {
        ctx->checkpoint_len = 0;
        return;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        ctx->checkpoint_len = 0;
        return;
    }
    size_t want = (size_t)st.st_size;
    if (want > CHECKPOINT_MAX_BYTES) {
        /* Cap at 62 pages so page directory count fits Apple's 0x3E check. */
        want = CHECKPOINT_MAX_BYTES;
    }
    size_t got = 0;
    while (got < want) {
        ssize_t n = read(fd, ctx->checkpoint + got, want - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    ctx->checkpoint_len = got;
    msc_log(ctx, "loaded checkpoint %s (%zu bytes, %zu pages)",
            ctx->checkpoint_path, got,
            got ? (got + CHECKPOINT_PAGE_CHUNK - 1) / CHECKPOINT_PAGE_CHUNK : 0);
    if (got) (void)checkpoint_expand_classic(ctx);
}

/* Return the number of 248-byte Checkpoint EVPD pages currently available. */
static size_t checkpoint_page_count(const msc_ctx_t *ctx) {
    if (ctx->checkpoint_len == 0) return 0;
    size_t n = (ctx->checkpoint_len + CHECKPOINT_PAGE_CHUNK - 1) / CHECKPOINT_PAGE_CHUNK;
    if (n > CHECKPOINT_MAX_PAGES) n = CHECKPOINT_MAX_PAGES;
    return n;
}

/* Read a little-endian 16-bit field. */
static inline uint16_t le16_rd(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

/* Write a little-endian 16-bit field. */
static inline void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* Read exactly count bytes at off, retrying EINTR, without a LUN helper yet. */
static ssize_t image_pread_all(int fd, void *buf, size_t count, uint64_t off) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    while (done < count) {
        ssize_t n = pread(fd, p + done, count - done, (off_t)(off + done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return done ? (ssize_t)done : n;
        done += (size_t)n;
    }
    return (ssize_t)done;
}

/*
 * True when the 512-byte sector at off is a FAT32 boot sector. The BPB's
 * file-system type is only a hint on FAT16/12, so the cluster count and the
 * 0x55AA signature are checked as well.
 */
static int fat32_boot_at(int fd, uint64_t base, uint64_t off) {
    uint8_t b[512];
    if (image_pread_all(fd, b, sizeof(b), base + off) != (ssize_t)sizeof(b)) return 0;
    if (b[510] != 0x55 || b[511] != 0xAA) return 0;
    if (memcmp(b + 0x52, "FAT32", 5) != 0) return 0;
    uint32_t fat_sz = le32_rd(b + 0x24);
    uint32_t total = le32_rd(b + 0x20);
    return fat_sz != 0 && total != 0;
}

/*
 * Byte offset of the FAT32 data volume in a whole-disk image. A bare FAT32
 * volume starts at zero. An MBR is tried in 512-byte and then 4 KiB units,
 * because the Classic's own MBR counts 4 KiB device blocks. Returns -1 when
 * there is no FAT32 volume (an HFS+ disk, for example).
 */
static int64_t fat32_volume_offset(int fd, uint64_t base, uint64_t bytes) {
    if (fat32_boot_at(fd, base, 0)) return 0;

    uint8_t mbr[512];
    if (image_pread_all(fd, mbr, sizeof(mbr), base) != (ssize_t)sizeof(mbr)) return -1;
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) return -1;
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = mbr + 446 + i * 16;
        if (e[4] != 0x0B && e[4] != 0x0C) continue;
        uint64_t start = le32_rd(e + 8);
        for (uint64_t unit = 512; unit <= 4096; unit *= 8) {
            uint64_t off = start * unit;
            if (off + 512 <= bytes && fat32_boot_at(fd, base, off)) return (int64_t)off;
        }
    }
    return -1;
}

/* FAT32 directory entry fields used by the read-only prefs lookup. */
#define FAT_ATTR_LFN 0x0FU
#define FAT_ATTR_DIR 0x10U

/* Follow one FAT32 cluster-chain entry; 0 means end, -1 means damage. */
static int32_t fat32_next(int fd, uint64_t base, uint64_t fat_base, uint32_t cluster) {
    uint8_t b[4];
    if (image_pread_all(fd, b, sizeof(b), base + fat_base + (uint64_t)cluster * 4) !=
        (ssize_t)sizeof(b)) return -1;
    uint32_t v = le32_rd(b) & 0x0FFFFFFFU;
    if (v >= 0x0FFFFFF8U) return 0;
    if (v < 2 || v >= 0x0FFFFFF7U) return -1;
    return (int32_t)v;
}

/* Copy one VFAT long-name entry into the caller's UTF-8/ASCII buffer. */
static void fat32_lfn_piece(const uint8_t *de, char *lfn, size_t cap) {
    size_t seq = (size_t)(de[0] & 0x1FU);
    if (!seq) return;
    size_t pos = (seq - 1U) * 13U;
    static const uint8_t offs[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    for (size_t i = 0; i < 13; i++) {
        uint16_t w = le16_rd(de + offs[i]);
        if (w == 0) break;
        if (pos + i < cap - 1 && w < 0x80) lfn[pos + i] = (char)w;
    }
}

/*
 * Find one name in a FAT32 directory. On success returns 1 and fills the
 * entry's first cluster and size; returns 0 for no such name, -1 for an
 * unreadable chain. Names are compared case-insensitively, as VFAT does.
 */
static int fat32_find_in_dir(int fd, uint64_t base, uint64_t data_base, uint32_t bps,
                             uint32_t spc, uint64_t fat_base, uint32_t first,
                             const char *name, uint32_t *out_cluster,
                             uint32_t *out_size, int *out_is_dir) {
    uint32_t cluster = first;
    size_t cluster_bytes = (size_t)bps * spc;
    uint8_t *buf = malloc(cluster_bytes);
    char lfn[256];
    size_t lfn_len = 0;
    int found_lfn = 0;
    if (!buf) return -1;

    while (cluster >= 2) {
        uint64_t off = data_base + (uint64_t)(cluster - 2) * cluster_bytes;
        if (image_pread_all(fd, buf, cluster_bytes, base + off) != (ssize_t)cluster_bytes) {
            free(buf);
            return -1;
        }
        for (size_t pos = 0; pos + 32 <= cluster_bytes; pos += 32) {
            const uint8_t *de = buf + pos;
            if (de[0] == 0x00) { free(buf); return 0; }
            if (de[0] == 0xE5) {
                memset(lfn, 0, sizeof(lfn));
                lfn_len = 0;
                found_lfn = 0;
                continue;
            }
            uint8_t attr = de[11];
            if ((attr & 0x3FU) == FAT_ATTR_LFN) {
                if (de[0] & 0x40U) {
                    memset(lfn, 0, sizeof(lfn));
                    lfn_len = 0;
                }
                fat32_lfn_piece(de, lfn, sizeof(lfn));
                size_t end = (size_t)((de[0] & 0x1FU) - 1U) * 13U + 13U;
                if (end > lfn_len) lfn_len = end > sizeof(lfn) - 1 ? sizeof(lfn) - 1 : end;
                found_lfn = 1;
                continue;
            }

            char short_name[13];
            size_t si = 0;
            for (size_t i = 0; i < 8 && de[i] != ' '; i++) short_name[si++] = (char)de[i];
            if (de[8] != ' ') {
                short_name[si++] = '.';
                for (size_t i = 8; i < 11 && de[i] != ' '; i++) short_name[si++] = (char)de[i];
            }
            short_name[si] = '\0';
            lfn[lfn_len] = '\0';
            int match = (found_lfn && strcasecmp(lfn, name) == 0) ||
                        (!found_lfn && strcasecmp(short_name, name) == 0);
            if (found_lfn && strcasecmp(lfn, name) == 0) match = 1;
            if (match) {
                if (out_cluster) *out_cluster = ((uint32_t)le16_rd(de + 20) << 16) |
                                                 le16_rd(de + 26);
                if (out_size) *out_size = le32_rd(de + 28);
                if (out_is_dir) *out_is_dir = (attr & FAT_ATTR_DIR) != 0;
                free(buf);
                return 1;
            }
            memset(lfn, 0, sizeof(lfn));
            lfn_len = 0;
            found_lfn = 0;
        }
        int32_t next = fat32_next(fd, base, fat_base, cluster);
        if (next < 0) { free(buf); return -1; }
        cluster = (uint32_t)next;
    }
    free(buf);
    return 0;
}

/*
 * Read iPod_Control/iTunes/iTunesPrefs from a FAT32 volume without mounting
 * it. Returns 0 for disk use off, 1 for on, -1 when the file or volume is not
 * readable (the caller then leaves disk use enabled, as a real iPod does).
 */
static int fat32_itunes_disk_use(int fd, uint64_t base, uint64_t bytes) {
    int64_t vol = fat32_volume_offset(fd, base, bytes);
    if (vol < 0) return -1;
    uint8_t bpb[512];
    if (image_pread_all(fd, bpb, sizeof(bpb), base + (uint64_t)vol) != (ssize_t)sizeof(bpb)) return -1;
    uint32_t bps = le16_rd(bpb + 0x0B);
    uint32_t spc = bpb[0x0D];
    uint32_t reserved = le16_rd(bpb + 0x0E);
    uint32_t fats = bpb[0x10];
    uint32_t fat_sz = le32_rd(bpb + 0x24);
    uint32_t root = le32_rd(bpb + 0x2C);
    if (bps < 512 || bps > 4096 || spc == 0 || fats == 0 || fat_sz == 0 || root < 2) return -1;

    uint64_t fat_base = (uint64_t)vol + (uint64_t)reserved * bps;
    uint64_t data_base = fat_base + (uint64_t)fats * fat_sz * bps;
    uint32_t cluster = root;
    const char *parts[] = { "iPod_Control", "iTunes", "iTunesPrefs" };
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        uint32_t next = 0, size = 0;
        int is_dir = 0;
        int rc = fat32_find_in_dir(fd, base, data_base, bps, spc, fat_base, cluster,
                                   parts[i], &next, &size, &is_dir);
        if (rc != 1) return -1;
        if (i + 1 == sizeof(parts) / sizeof(parts[0])) {
            if (is_dir || size < 32) return -1;
            uint8_t prefs[32];
            uint64_t off = data_base + (uint64_t)(next - 2) * bps * spc;
            if (image_pread_all(fd, prefs, sizeof(prefs), off) != (ssize_t)sizeof(prefs)) return -1;
            if (memcmp(prefs, "frpd", 4) != 0) return -1;
            return prefs[0x1F] ? 1 : 0;
        }
        if (!is_dir) return -1;
        cluster = next;
    }
    return -1;
}

/*
 * Apply the host's Enable Disk Use setting to a LUN. PODIUM_ITUNES_PREFS is a
 * direct 32+ byte record for tests or an explicitly mounted volume; otherwise
 * a FAT32 image is read in place. HFS+ and a missing prefs file leave the
 * default (enabled), because the host itself applies the setting there.
 */
static int lun_disk_use_init(msc_lun_t *lun) {
    lun->disk_use = 1;
    const char *explicit_path = getenv("PODIUM_ITUNES_PREFS");
    if (explicit_path && *explicit_path) {
        uint8_t prefs[32];
        int fd = open(explicit_path, O_RDONLY);
        if (fd >= 0) {
            ssize_t n = image_pread_all(fd, prefs, sizeof(prefs), 0);
            close(fd);
            if (n == (ssize_t)sizeof(prefs) && memcmp(prefs, "frpd", 4) == 0) {
                lun->disk_use = prefs[0x1F] ? 1 : 0;
            }
        }
        return lun->disk_use;
    }
    if (lun->fd >= 0 && lun->num_blocks) {
        int rc = fat32_itunes_disk_use(lun->fd, lun->offset, lun->range_size);
        if (rc >= 0) lun->disk_use = rc;
    }
    return lun->disk_use;
}

/* Read one hexadecimal value from a sysfs health attribute. */
static int read_hex_attr(const char *path, unsigned *out) {
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;
    unsigned v = 0;
    int ok = fscanf(fp, "%x", &v) == 1;
    fclose(fp);
    if (ok && out) *out = v;
    return ok ? 0 : -1;
}

/*
 * Report whether the backing flash is warning about wear. Linux exposes the
 * eMMC/SD health fields on the block device; a plain image has none, and a
 * card without the fields is reported healthy. PODIUM_SMART_STATUS=fail is
 * the explicit override for a test or an owner who has a failing card.
 */
static int lun_smart_fail(const msc_lun_t *lun) {
    const char *override = getenv("PODIUM_SMART_STATUS");
    if (override && *override) return strcasecmp(override, "pass") != 0;

    const char *name = strrchr(lun->path, '/');
    name = name ? name + 1 : lun->path;
    char path[PATH_MAX];
    unsigned v = 0;
    snprintf(path, sizeof(path), "/sys/class/block/%s/device/pre_eol_info", name);
    if (read_hex_attr(path, &v) == 0 && v >= 2) return 1;
    snprintf(path, sizeof(path), "/sys/class/block/%s/device/life_time", name);
    if (read_hex_attr(path, &v) == 0 && v >= 0x0B) return 1;
    return 0;
}

/* Fill the 512-byte SMART READ DATA page. */
static void smart_read_data_fill(uint8_t *b) {
    memset(b, 0, 512);
    b[0] = 0x10; /* SMART data structure revision 1.0 */
    b[1] = 0x00;
    b[362] = 0x02; /* off-line data collection completed without error */
    b[363] = 0x00; /* last self-test completed without error */
    b[367] = 0x01; /* off-line immediate supported */
    uint8_t sum = 0;
    for (int i = 0; i < 511; i++) sum = (uint8_t)(sum + b[i]);
    b[511] = (uint8_t)(0 - sum);
}

/* Fill a minimal ATA IDENTIFY DEVICE page for a non-rotating flash disk. */
static void ata_identify_fill(uint8_t *b) {
    memset(b, 0, 512);
    put_le16(b + 0, 0x0040);   /* fixed device, not removable */
    put_le16(b + 98, 0x0F00);  /* LBA and DMA supported */
    put_le16(b + 164, 0x0001); /* SMART feature set supported */
    put_le16(b + 166, 0x0001); /* SMART feature set enabled */
    put_le16(b + 168, 0x0001); /* SMART feature set enabled */
    put_le16(b + 174, 0x0001); /* SMART feature set enabled */
    put_le16(b + 434, 0x0001); /* nominal media rotation rate: non-rotating */
    uint16_t sum = 0;
    for (int i = 0; i < 255; i++) sum = (uint16_t)(sum + le16_rd(b + i * 2));
    put_le16(b + 510, (uint16_t)(0 - sum));
}

/*
 * Answer ATA PASS-THROUGH (12/16) for the commands a health tool sends. The
 * CDB field positions are SAT: feature/count/LBA/device/command, with the 16
 * byte form putting the high byte of each ATA register before its low byte.
 */
static int handle_ata_passthrough(msc_lun_t *lun, const uint8_t *cdb,
                                   uint8_t cdb_len, uint8_t *rsp_buf,
                                   uint32_t *out_len, msc_dir_t *dir_out) {
    int is16 = cdb[0] == SCSI_ATA_PASS_THROUGH_16;
    if ((is16 && cdb_len < 16) || (!is16 && cdb_len < 12)) {
        return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_FIELD_CDB, 0x00);
    }
    uint8_t feature, count, lba_low, lba_mid, lba_high, device, command;
    if (is16) {
        feature = cdb[4];
        count = cdb[6];
        lba_low = cdb[8];
        lba_mid = cdb[10];
        lba_high = cdb[12];
        device = cdb[13];
        command = cdb[14];
    } else {
        feature = cdb[3];
        count = cdb[4];
        lba_low = cdb[5];
        lba_mid = cdb[6];
        lba_high = cdb[7];
        device = cdb[8];
        command = cdb[9];
    }
    (void)lba_high;
    (void)device;

    if (command == ATA_IDENTIFY_DEVICE) {
        ata_identify_fill(rsp_buf);
        *dir_out = DIR_IN;
        *out_len = 512;
        clear_sense(lun);
        return 0;
    }
    if (command != ATA_SMART) {
        return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_FIELD_CDB, 0x00);
    }

    int fail = lun_smart_fail(lun);
    switch (feature) {
    case ATA_SMART_READ_DATA:
        (void)count;
        (void)lba_low;
        (void)lba_mid;
        smart_read_data_fill(rsp_buf);
        *dir_out = DIR_IN;
        *out_len = 512;
        clear_sense(lun);
        return 0;
    case ATA_SMART_READ_LOG: {
        uint32_t sectors = count ? count : 1;
        if (sectors > MSC_IO_BUF_SIZE / 512) sectors = MSC_IO_BUF_SIZE / 512;
        memset(rsp_buf, 0, sectors * 512);
        for (uint32_t i = 0; i < sectors; i++) {
            uint8_t sum = 0;
            for (int j = 0; j < 511; j++) sum = (uint8_t)(sum + rsp_buf[i * 512 + j]);
            rsp_buf[i * 512 + 511] = (uint8_t)(0 - sum);
        }
        *dir_out = DIR_IN;
        *out_len = sectors * 512;
        clear_sense(lun);
        return 0;
    }
    case ATA_SMART_RETURN_STATUS:
        if (fail) return set_sense(lun, SK_MEDIUM_ERROR, 0x00, 0x00);
        *dir_out = DIR_NONE;
        *out_len = 0;
        clear_sense(lun);
        return 0;
    case ATA_SMART_EXEC_OFFLINE:
        *dir_out = DIR_NONE;
        *out_len = 0;
        clear_sense(lun);
        return 0;
    default:
        (void)lba_low;
        (void)lba_mid;
        return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_FIELD_CDB, 0x00);
    }
}

/*
 * Parse a --lun specification: PATH[:ro][:ipod|:disk][:label=TEXT]
 * Returns 0 on success, -1 on syntax or open/size error.
 */
static int parse_lun_spec(msc_ctx_t *ctx, int idx, const char *spec) {
    if (!spec || !*spec || idx < 0 || idx >= MSC_MAX_LUNS) return -1;
    msc_lun_t *lun = &ctx->luns[idx];
    memset(lun, 0, sizeof(*lun));
    lun->fd = -1;
    lun->sector_size = MSC_SECTOR_SIZE;
    /* Default identity inherits global daemon vendor/product/rev */
    memcpy(lun->vendor, ctx->vendor, sizeof(lun->vendor));
    memcpy(lun->product, ctx->product, sizeof(lun->product));
    memcpy(lun->rev, ctx->rev, sizeof(lun->rev));
    /* First LUN defaults to iPod; secondary LUNs default to generic disk */
    lun->is_ipod = (idx == 0) ? 1 : 0;

    char copy[PATH_MAX + 128];
    if (strlen(spec) >= sizeof(copy)) return -1;
    strcpy(copy, spec);

    char *save = NULL;
    char *tok = strtok_r(copy, ":", &save);
    if (!tok) return -1;
    if (strlen(tok) >= sizeof(lun->path)) return -1;
    strcpy(lun->path, tok);

    while ((tok = strtok_r(NULL, ":", &save)) != NULL) {
        if (strcmp(tok, "ro") == 0) {
            lun->read_only = 1;
        } else if (strcmp(tok, "ipod") == 0) {
            lun->is_ipod = 1;
        } else if (strcmp(tok, "disk") == 0) {
            lun->is_ipod = 0;
            copy_padded(lun->vendor, 8, "Y2Linux ");
            copy_padded(lun->product, 16, "SD Storage      ");
            copy_padded(lun->rev, 4, "1.00");
        } else if (strncmp(tok, "label=", 6) == 0) {
            copy_padded(lun->product, 16, tok + 6);
        } else if (strncmp(tok, "offset=", 7) == 0 ||
                   strncmp(tok, "size=", 5) == 0 ||
                   strncmp(tok, "sector=", 7) == 0) {
            const char *val = strchr(tok, '=') + 1;
            char *end = NULL;
            errno = 0;
            unsigned long long v = strtoull(val, &end, 0);
            if (errno || !end || *end) return -1;
            if (strncmp(tok, "offset=", 7) == 0) lun->offset = (uint64_t)v;
            else if (strncmp(tok, "size=", 5) == 0) lun->range_size = (uint64_t)v;
            else {
                if (v != 512 && v != 4096) return -1;
                lun->sector_size = (uint64_t)v;
            }
        } else {
            return -1;
        }
    }

    if (strcmp(lun->path, "none") == 0) {
        lun->fd = -1;
        lun->num_blocks = 0;
        return 0;
    }

    int flags = lun->read_only ? O_RDONLY : O_RDWR;
    lun->fd = open(lun->path, flags);
    if (lun->fd < 0 && !lun->read_only && (errno == EROFS || errno == EACCES)) {
        lun->read_only = 1;
        lun->fd = open(lun->path, O_RDONLY);
    }
    if (lun->fd < 0) return -1;

    uint64_t bytes = 0;
    struct stat st;
    if (fstat(lun->fd, &st) == 0 && S_ISBLK(st.st_mode)) {
        if (ioctl(lun->fd, BLKGETSIZE64, &bytes) != 0) {
            close(lun->fd);
            lun->fd = -1;
            return -1;
        }
    } else if (fstat(lun->fd, &st) == 0) {
        bytes = (uint64_t)st.st_size;
    }
    if (lun->offset > bytes) {
        close(lun->fd);
        lun->fd = -1;
        return -1;
    }
    uint64_t avail = bytes - lun->offset;
    if (lun->range_size) {
        if (lun->range_size > avail) {
            close(lun->fd);
            lun->fd = -1;
            return -1;
        }
        avail = lun->range_size;
    } else {
        lun->range_size = avail;
    }
    if (lun->offset % lun->sector_size) {
        close(lun->fd);
        lun->fd = -1;
        return -1;
    }
    lun->num_blocks = avail / lun->sector_size;
    /* The guard protects a firmware partition inside a whole-disk export. A
     * range export starts at the data volume, which holds no firmware; the
     * whole-disk MBR at offset 0 must not make LBA 63 of the volume look
     * protected. */
    fwguard_range range = { 0, 0 };
    if (lun->offset == 0) fwguard_detect(lun->fd, &range);
    lun->protect_start = range.start;
    lun->protect_blocks = range.blocks;
    lun_disk_use_init(lun);
    if (!lun->disk_use) {
        msc_log(ctx, "lun%d iTunesPrefs disables disk use; host sees no medium", idx);
    }
    return 0;
}

/* Read count bytes at byte_off from lun->fd with retry on EINTR. */
static ssize_t lun_pread_all(const msc_lun_t *lun, void *buf, size_t count, uint64_t off) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    while (done < count) {
        ssize_t n = pread(lun->fd, p + done, count - done, (off_t)(lun->offset + off + done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    return (ssize_t)done;
}

/* Write count bytes at byte_off to lun->fd with retry on EINTR. */
static ssize_t lun_pwrite_all(const msc_lun_t *lun, const void *buf, size_t count, uint64_t off) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t done = 0;
    while (done < count) {
        ssize_t n = pwrite(lun->fd, p + done, count - done, (off_t)(lun->offset + off + done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    return (ssize_t)done;
}

/* Build a standard or EVPD INQUIRY response into rsp_buf. */
static int handle_inquiry(msc_ctx_t *ctx, msc_lun_t *lun, const uint8_t *cdb,
                          uint8_t *rsp_buf, uint32_t *out_len) {
    int evpd = (cdb[1] & 0x01U) != 0;
    uint8_t page = cdb[2];
    uint32_t alloc_len = be16(cdb + 3);

    if (!evpd) {
        if (page != 0) {
            return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_FIELD_CDB, 0x00);
        }
        uint8_t std_inq[36];
        memset(std_inq, 0, sizeof(std_inq));
        std_inq[0] = 0x00; /* Direct-access block device */
        std_inq[1] = 0x80; /* RMB=1: removable medium */
        std_inq[2] = 0x00; /* Version 0 matches standard iPod USB mass storage */
        std_inq[3] = 0x02; /* Response data format 2 */
        std_inq[4] = 31;   /* Additional length = 36 - 5 */
        memcpy(std_inq + 8, lun->vendor, 8);
        memcpy(std_inq + 16, lun->product, 16);
        memcpy(std_inq + 32, lun->rev, 4);
        uint32_t n = alloc_len < sizeof(std_inq) ? alloc_len : (uint32_t)sizeof(std_inq);
        if (n) memcpy(rsp_buf, std_inq, n);
        *out_len = n;
        clear_sense(lun);
        return 0;
    }

    size_t cp_pages = lun->is_ipod ? checkpoint_page_count(ctx) : 0;
    uint8_t page_buf[512];
    uint32_t page_len = 0;
    memset(page_buf, 0, sizeof(page_buf));

    if (page == 0x00U) {
        /* Supported VPD pages list in ascending page-code order */
        uint8_t idx = 4;
        page_buf[idx++] = 0x00U;
        page_buf[idx++] = 0x80U;
        page_buf[idx++] = 0x83U;
        if (cp_pages > 0) {
            page_buf[idx++] = CHECKPOINT_PAGE_DIR;
            for (size_t i = 0; i < cp_pages; i++) {
                page_buf[idx++] = (uint8_t)(CHECKPOINT_PAGE_FIRST + i);
            }
        }
        page_buf[1] = 0x00U;
        page_buf[3] = (uint8_t)(idx - 4);
        page_len = idx;
    } else if (page == 0x80U) {
        /* Unit Serial Number page */
        const char *ser = ctx->serial[0] ? ctx->serial : "000000000000";
        size_t slen = strlen(ser);
        if (slen > 200) slen = 200;
        page_buf[1] = 0x80U;
        page_buf[3] = (uint8_t)slen;
        memcpy(page_buf + 4, ser, slen);
        page_len = (uint32_t)(4 + slen);
    } else if (page == 0x83U) {
        /* Device Identification page: T10 vendor + serial/GUID string */
        char ident[128];
        const char *ser = ctx->serial[0] ? ctx->serial : "000000000000";
        snprintf(ident, sizeof(ident), "%.8s%.16s%s", lun->vendor, lun->product, ser);
        size_t ilen = strlen(ident);
        if (ilen > 200) ilen = 200;
        page_buf[1] = 0x83U;
        page_buf[3] = (uint8_t)(4 + ilen);
        page_buf[4] = 0x02U; /* ASCII */
        page_buf[5] = 0x01U; /* T10 Vendor ID based */
        page_buf[7] = (uint8_t)ilen;
        memcpy(page_buf + 8, ident, ilen);
        page_len = (uint32_t)(8 + ilen);
    } else if (page == CHECKPOINT_PAGE_DIR && cp_pages > 0) {
        /* Apple Checkpoint page directory: count at byte 3, page IDs at byte 4+ */
        page_buf[1] = CHECKPOINT_PAGE_DIR;
        page_buf[3] = (uint8_t)cp_pages;
        for (size_t i = 0; i < cp_pages; i++) {
            page_buf[4 + i] = (uint8_t)(CHECKPOINT_PAGE_FIRST + i);
        }
        page_len = (uint32_t)(4 + cp_pages);
    } else if (cp_pages > 0 && page >= CHECKPOINT_PAGE_FIRST &&
               (size_t)(page - CHECKPOINT_PAGE_FIRST) < cp_pages) {
        /* Apple Checkpoint XML slice page */
        size_t pidx = (size_t)(page - CHECKPOINT_PAGE_FIRST);
        size_t off = pidx * CHECKPOINT_PAGE_CHUNK;
        size_t rem = ctx->checkpoint_len - off;
        size_t chunk = rem > CHECKPOINT_PAGE_CHUNK ? CHECKPOINT_PAGE_CHUNK : rem;
        page_buf[1] = page;
        page_buf[3] = (uint8_t)chunk;
        memcpy(page_buf + 4, ctx->checkpoint + off, chunk);
        page_len = (uint32_t)(4 + chunk);
    } else {
        return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_FIELD_CDB, 0x00);
    }

    uint32_t n = alloc_len < page_len ? alloc_len : page_len;
    if (n) memcpy(rsp_buf, page_buf, n);
    *out_len = n;
    clear_sense(lun);
    return 0;
}

/*
 * Check whether the host may use the medium. A real iPod with Enable Disk Use
 * off still enumerates and answers its Apple identity pages, but its disk
 * reports no medium; the sync host then offers to sync without mounting it.
 */
static int ensure_media_ready(msc_lun_t *lun) {
    if (lun->fd < 0 || lun->num_blocks == 0 || lun->ejected || !lun->disk_use) {
        set_sense(lun, SK_NOT_READY, ASC_MEDIUM_NOT_PRESENT, 0x00);
        return -1;
    }
    return 0;
}

/*
 * Parse a SCSI CDB on a LUN for block-metadata / non-streaming commands,
 * or validate & extract LBA/count for READ/WRITE streaming.
 *
 * For non-block commands, fills rsp_buf and sets *out_len (or performs
 * state changes) and sets *is_blk_rw = 0.
 * For READ/WRITE commands, validates LBA range and read-only policy and sets
 * *is_blk_rw = 1 with *rw_lba and *rw_blocks filled in.
 *
 * Returns SCSI status: 0 = GOOD, 1 = CHECK CONDITION.
 */
static int scsi_prepare_cmd(msc_ctx_t *ctx, int lun_idx, const uint8_t *cdb,
                            uint8_t cdb_len, msc_dir_t *dir_out,
                            uint8_t *rsp_buf, uint32_t *out_len,
                            int *is_blk_rw, uint64_t *rw_lba, uint32_t *rw_blocks) {
    *is_blk_rw = 0;
    *rw_lba = 0;
    *rw_blocks = 0;
    *out_len = 0;
    *dir_out = DIR_NONE;

    if (lun_idx < 0 || lun_idx >= ctx->num_luns) {
        return 1;
    }
    msc_lun_t *lun = &ctx->luns[lun_idx];
    uint8_t op = cdb[0];

    switch (op) {
    case SCSI_TEST_UNIT_READY:
        if (ensure_media_ready(lun) != 0) return 1;
        clear_sense(lun);
        return 0;

    case SCSI_REQUEST_SENSE: {
        *dir_out = DIR_IN;
        uint32_t alloc_len = cdb_len >= 5 ? cdb[4] : 18U;
        uint8_t sense[18];
        memset(sense, 0, sizeof(sense));
        sense[0] = 0x70U; /* Fixed-format current error */
        sense[2] = lun->sense_key;
        sense[7] = 10U;   /* Additional sense length */
        sense[12] = lun->sense_asc;
        sense[13] = lun->sense_ascq;
        uint32_t n = alloc_len < sizeof(sense) ? alloc_len : (uint32_t)sizeof(sense);
        if (n) memcpy(rsp_buf, sense, n);
        *out_len = n;
        clear_sense(lun);
        return 0;
    }

    case SCSI_INQUIRY:
        *dir_out = DIR_IN;
        return handle_inquiry(ctx, lun, cdb, rsp_buf, out_len);

    case SCSI_ATA_PASS_THROUGH_12:
    case SCSI_ATA_PASS_THROUGH_16:
        return handle_ata_passthrough(lun, cdb, cdb_len, rsp_buf, out_len, dir_out);

    case SCSI_MODE_SENSE_6:
    case SCSI_MODE_SENSE_10: {
        *dir_out = DIR_IN;
        uint8_t pc_page = cdb[2];
        uint8_t page_code = pc_page & 0x3FU;
        uint8_t pc = (pc_page >> 6) & 0x03U;
        uint32_t alloc_len = (op == SCSI_MODE_SENSE_6) ? cdb[4] : be16(cdb + 7);
        uint8_t buf[64];
        memset(buf, 0, sizeof(buf));
        size_t hdr_len = (op == SCSI_MODE_SENSE_6) ? 4U : 8U;
        size_t pos = hdr_len;

        if (pc != 3 && (page_code == 0x08U || page_code == 0x3FU)) {
            /* Caching mode page (0x08): write-back/read cache enabled */
            buf[pos++] = 0x08U;
            buf[pos++] = 0x12U;
            buf[pos++] = 0x04U; /* WCE=1 */
            pos += 17;
        } else if (page_code != 0x00U && page_code != 0x1CU && page_code != 0x3FU) {
            return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_FIELD_CDB, 0x00);
        }

        if (op == SCSI_MODE_SENSE_6) {
            buf[0] = (uint8_t)(pos - 1);
            buf[2] = lun->read_only ? 0x80U : 0x00U;
        } else {
            put_be16(buf, (uint16_t)(pos - 2));
            buf[3] = lun->read_only ? 0x80U : 0x00U;
        }
        uint32_t n = alloc_len < pos ? alloc_len : (uint32_t)pos;
        if (n) memcpy(rsp_buf, buf, n);
        *out_len = n;
        clear_sense(lun);
        return 0;
    }

    case SCSI_MODE_SELECT_6:
    case SCSI_MODE_SELECT_10:
        *dir_out = DIR_OUT;
        *out_len = (op == SCSI_MODE_SELECT_6) ? cdb[4] : be16(cdb + 7);
        clear_sense(lun);
        return 0;

    case SCSI_PREVENT_ALLOW:
        lun->prevented = (cdb[4] & 0x01U) != 0;
        clear_sense(lun);
        return 0;

    case SCSI_START_STOP_UNIT: {
        int loej = (cdb[4] & 0x02U) != 0;
        int start = (cdb[4] & 0x01U) != 0;
        /* A host's eject is START STOP UNIT with Start=0. macOS sends
         * CDB[4]=0x00 (LoEj=0, Stop Unit); Linux sends 0x02 (LoEj=1).
         * Both end the host's use of the medium. Start=1 (0x01/0x03) is a
         * load/start and keeps the medium present. */
        if (!start) {
            if (lun->fd >= 0 && !lun->read_only) (void)fdatasync(lun->fd);
            lun->ejected = 1;
            state_sync_eject(ctx, lun_idx);
            msc_log(ctx, "lun%d ejected by host (LoEj %d, Start %d)", lun_idx, loej, start);
        } else {
            if (lun->fd >= 0 && lun->num_blocks > 0) {
                lun->ejected = 0;
                /* The host writes iTunesPrefs before starting/ejecting a
                 * volume, so a new START STOP UNIT is the point to re-read
                 * the setting rather than requiring a daemon restart. */
                lun_disk_use_init(lun);
                state_sync_eject(ctx, lun_idx);
            }
        }
        clear_sense(lun);
        return 0;
    }

    case SCSI_READ_FMT_CAPS: {
        *dir_out = DIR_IN;
        if (ensure_media_ready(lun) != 0) return 1;
        uint32_t alloc_len = be16(cdb + 7);
        uint32_t blk32 = lun->num_blocks > 0xFFFFFFFFULL ? 0xFFFFFFFFU
                                                         : (uint32_t)lun->num_blocks;
        uint8_t buf[12];
        memset(buf, 0, sizeof(buf));
        buf[3] = 8U;
        put_be32(buf + 4, blk32);
        buf[8] = 0x02U; /* Formatted media */
        buf[9] = (uint8_t)((lun->sector_size >> 16) & 0xFFU);
        buf[10] = (uint8_t)((lun->sector_size >> 8) & 0xFFU);
        buf[11] = (uint8_t)(lun->sector_size & 0xFFU);
        uint32_t n = alloc_len < sizeof(buf) ? alloc_len : (uint32_t)sizeof(buf);
        if (n) memcpy(rsp_buf, buf, n);
        *out_len = n;
        clear_sense(lun);
        return 0;
    }

    case SCSI_READ_CAPACITY_10: {
        *dir_out = DIR_IN;
        if (ensure_media_ready(lun) != 0) return 1;
        uint64_t last = lun->num_blocks - 1ULL;
        uint32_t last32 = last > 0xFFFFFFFFULL ? 0xFFFFFFFFU : (uint32_t)last;
        put_be32(rsp_buf, last32);
        put_be32(rsp_buf + 4, (uint32_t)lun->sector_size);
        *out_len = 8U;
        clear_sense(lun);
        return 0;
    }

    case SCSI_SERVICE_ACTION_IN:
        if ((cdb[1] & 0x1FU) == 0x10U) { /* READ CAPACITY(16) */
            *dir_out = DIR_IN;
            if (ensure_media_ready(lun) != 0) return 1;
            uint32_t alloc_len = be32(cdb + 10);
            uint8_t buf[32];
            memset(buf, 0, sizeof(buf));
            put_be64(buf, lun->num_blocks - 1ULL);
            put_be32(buf + 8, (uint32_t)lun->sector_size);
            uint32_t n = alloc_len < sizeof(buf) ? alloc_len : (uint32_t)sizeof(buf);
            if (n) memcpy(rsp_buf, buf, n);
            *out_len = n;
            clear_sense(lun);
            return 0;
        }
        return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_FIELD_CDB, 0x00);

    case SCSI_SYNCHRONIZE_CACHE:
        if (ensure_media_ready(lun) != 0) return 1;
        if (!lun->read_only && lun->fd >= 0) (void)fdatasync(lun->fd);
        clear_sense(lun);
        return 0;

    case SCSI_VERIFY_10:
    case SCSI_READ_6:
    case SCSI_READ_10:
    case SCSI_READ_16:
    case SCSI_WRITE_6:
    case SCSI_WRITE_10:
    case SCSI_WRITE_VERIFY_10:
    case SCSI_WRITE_16: {
        int is_write = (op == SCSI_WRITE_6 || op == SCSI_WRITE_10 ||
                        op == SCSI_WRITE_VERIFY_10 || op == SCSI_WRITE_16);
        int is_verify = (op == SCSI_VERIFY_10);
        *dir_out = is_verify ? DIR_NONE : (is_write ? DIR_OUT : DIR_IN);
        if (ensure_media_ready(lun) != 0) return 1;
        if (is_write && lun->read_only) {
            return set_sense(lun, SK_DATA_PROTECT, ASC_WRITE_PROTECTED, 0x00);
        }

        uint64_t lba = 0;
        uint32_t cnt = 0;
        if (op == SCSI_READ_6 || op == SCSI_WRITE_6) {
            lba = ((uint64_t)(cdb[1] & 0x1FU) << 16) | be16(cdb + 2);
            cnt = cdb[4] ? cdb[4] : 256U;
        } else if (op == SCSI_READ_16 || op == SCSI_WRITE_16) {
            lba = be64(cdb + 2);
            cnt = be32(cdb + 10);
        } else {
            lba = be32(cdb + 2);
            cnt = be16(cdb + 7);
        }
        fwguard_range protected = { lun->protect_start, lun->protect_blocks };
        if (is_write && fwguard_overlaps(&protected, lba, cnt)) {
            /* A host may replace the media volume but not the firmware
             * partition; the latter is a separate, hidden area on an iPod. */
            return set_sense(lun, SK_DATA_PROTECT, ASC_WRITE_PROTECTED, 0x00);
        }
        if (lba > lun->num_blocks || (uint64_t)cnt > lun->num_blocks - lba) {
            return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_LBA_OUT_OF_RANGE, 0x00);
        }
        clear_sense(lun);
        if (is_verify || cnt == 0) {
            *dir_out = DIR_NONE;
            return 0;
        }
        *is_blk_rw = 1;
        *rw_lba = lba;
        *rw_blocks = cnt;
        return 0;
    }

    default:
        return set_sense(lun, SK_ILLEGAL_REQUEST, ASC_INVALID_COMMAND, 0x00);
    }
}

#ifdef PODIUM_MSC_TEST
/*
 * Self-contained SCSI execution hook used by host unit tests without needing
 * Linux FunctionFS kernel endpoints. Supports all control and block commands
 * up to data_buf_cap bytes.
 */
int podium_msc_test_exec(msc_ctx_t *ctx, int lun_idx, const uint8_t *cdb, uint8_t cdb_len,
                         const uint8_t *out_data, uint32_t out_len,
                         uint8_t *in_data, uint32_t *in_len) {
    msc_dir_t dir = DIR_NONE;
    uint32_t len = 0;
    int is_rw = 0;
    uint64_t lba = 0;
    uint32_t blocks = 0;
    uint8_t small_rsp[512];

    if (in_len) *in_len = 0;
    int rc = scsi_prepare_cmd(ctx, lun_idx, cdb, cdb_len, &dir, small_rsp, &len,
                              &is_rw, &lba, &blocks);
    if (rc != 0) return rc;

    if (!is_rw) {
        if (dir == DIR_IN && in_data && in_len) {
            memcpy(in_data, small_rsp, len);
            *in_len = len;
        }
        return 0;
    }

    msc_lun_t *lun = &ctx->luns[lun_idx];
    size_t byte_len = (size_t)blocks * (size_t)lun->sector_size;
    if (dir == DIR_IN) {
        if (lun_pread_all(lun, in_data, byte_len, lba * lun->sector_size) < 0) {
            return set_sense(lun, SK_MEDIUM_ERROR, ASC_READ_ERROR, 0x00);
        }
        if (in_len) *in_len = (uint32_t)byte_len;
    } else if (dir == DIR_OUT) {
        if (out_len < byte_len) return 1;
        if (lun_pwrite_all(lun, out_data, byte_len, lba * lun->sector_size) < 0) {
            return set_sense(lun, SK_MEDIUM_ERROR, ASC_WRITE_ERROR, 0x00);
        }
    }
    return 0;
}
#endif

#ifndef PODIUM_MSC_TEST

/* Signal handler setting stop or checkpoint-reload flags without unsafe calls. */
static void on_signal(int sig) {
    if (sig == SIGHUP) {
        g_msc.reload_checkpoint = 1;
    } else {
        g_msc.stop = 1;
    }
}

/* Read exact length from a FunctionFS bulk endpoint; return -1 on USB reset/err. */
static int ffs_read_exact(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = read(fd, p + done, len - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    return 0;
}

/* Write exact length to a FunctionFS bulk endpoint; return -1 on USB reset/err. */
static int ffs_write_exact(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, p + done, len - done);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return -1;
        done += (size_t)n;
    }
    return 0;
}

/*
 * Open FunctionFS ep1 (IN) and ep2 (OUT) on transition to configured state, and
 * write FunctionFS v2 descriptors + strings on ep0 beforehand.
 */
static int ffs_init_ep0(msc_ctx_t *ctx) {
    char p0[PATH_MAX + 16];
    snprintf(p0, sizeof(p0), "%s/ep0", ctx->ffs_dir);
    ctx->ep0_fd = open(p0, O_RDWR);
    if (ctx->ep0_fd < 0) {
        msc_log(ctx, "open %s failed: %s", p0, strerror(errno));
        return -1;
    }

    struct msc_ffs_descs descs;
    memset(&descs, 0, sizeof(descs));
    descs.head.magic = htole32(FUNCTIONFS_DESCRIPTORS_MAGIC_V2);
    descs.head.length = htole32(sizeof(descs));
    descs.head.flags = htole32(FUNCTIONFS_HAS_FS_DESC | FUNCTIONFS_HAS_HS_DESC);
    descs.fs_count = htole32(3);
    descs.hs_count = htole32(3);

    descs.fs_descs.intf.bLength = sizeof(descs.fs_descs.intf);
    descs.fs_descs.intf.bDescriptorType = USB_DT_INTERFACE;
    descs.fs_descs.intf.bNumEndpoints = 2;
    descs.fs_descs.intf.bInterfaceClass = BOT_CLASS_CODE;
    descs.fs_descs.intf.bInterfaceSubClass = BOT_SUBCLASS_SCSI;
    descs.fs_descs.intf.bInterfaceProtocol = BOT_PROTOCOL_BULK_ONLY;
    descs.fs_descs.intf.iInterface = 1;

    descs.fs_descs.ep_in.bLength = USB_DT_ENDPOINT_SIZE;
    descs.fs_descs.ep_in.bDescriptorType = USB_DT_ENDPOINT;
    descs.fs_descs.ep_in.bEndpointAddress = USB_DIR_IN | 1;
    descs.fs_descs.ep_in.bmAttributes = USB_ENDPOINT_XFER_BULK;
    descs.fs_descs.ep_in.wMaxPacketSize = htole16(64);

    descs.fs_descs.ep_out.bLength = USB_DT_ENDPOINT_SIZE;
    descs.fs_descs.ep_out.bDescriptorType = USB_DT_ENDPOINT;
    descs.fs_descs.ep_out.bEndpointAddress = USB_DIR_OUT | 2;
    descs.fs_descs.ep_out.bmAttributes = USB_ENDPOINT_XFER_BULK;
    descs.fs_descs.ep_out.wMaxPacketSize = htole16(64);

    /* fs_descs and hs_descs are distinct anonymous struct types; copy the
     * common layout rather than assigning between incompatible types. */
    memcpy(&descs.hs_descs, &descs.fs_descs, sizeof(descs.fs_descs));
    descs.hs_descs.ep_in.wMaxPacketSize = htole16(512);
    descs.hs_descs.ep_out.wMaxPacketSize = htole16(512);

    if (write(ctx->ep0_fd, &descs, sizeof(descs)) != (ssize_t)sizeof(descs)) {
        msc_log(ctx, "write ep0 descriptors failed: %s", strerror(errno));
        close(ctx->ep0_fd);
        ctx->ep0_fd = -1;
        return -1;
    }

    struct msc_ffs_strings strs;
    memset(&strs, 0, sizeof(strs));
    strs.head.magic = htole32(FUNCTIONFS_STRINGS_MAGIC);
    strs.head.length = htole32(sizeof(strs));
    strs.head.str_count = htole32(1);
    strs.head.lang_count = htole32(1);
    strs.lang0.code = htole16(0x0409);
    memcpy(strs.lang0.str1, "Apple iPod", 11);

    if (write(ctx->ep0_fd, &strs, sizeof(strs)) != (ssize_t)sizeof(strs)) {
        msc_log(ctx, "write ep0 strings failed: %s", strerror(errno));
        close(ctx->ep0_fd);
        ctx->ep0_fd = -1;
        return -1;
    }

    char p_in[PATH_MAX + 16], p_out[PATH_MAX + 16];
    snprintf(p_in, sizeof(p_in), "%s/ep1", ctx->ffs_dir);
    snprintf(p_out, sizeof(p_out), "%s/ep2", ctx->ffs_dir);
    ctx->ep_in_fd = open(p_in, O_RDWR);
    ctx->ep_out_fd = open(p_out, O_RDWR);
    if (ctx->ep_in_fd < 0 || ctx->ep_out_fd < 0) {
        msc_log(ctx, "open bulk endpoints failed: %s", strerror(errno));
        if (ctx->ep_in_fd >= 0) close(ctx->ep_in_fd);
        if (ctx->ep_out_fd >= 0) close(ctx->ep_out_fd);
        ctx->ep_in_fd = -1;
        ctx->ep_out_fd = -1;
        close(ctx->ep0_fd);
        ctx->ep0_fd = -1;
        return -1;
    }
    return 0;
}

/* Acknowledge zero-length EP0 request or stall when unsupported. */
static void ep0_complete_setup(int ep0, const struct usb_ctrlrequest *req, int ok,
                               const void *in_data, size_t in_len) {
    uint8_t dummy = 0;
    int dir_in = (req->bRequestType & USB_DIR_IN) != 0;
    if (!ok) {
        /* Calling the wrong-direction syscall on ep0 triggers usb_ep_set_halt. */
        if (dir_in) {
            (void)read(ep0, &dummy, 0);
        } else {
            (void)write(ep0, &dummy, 0);
        }
        return;
    }
    if (dir_in) {
        size_t wlen = le16toh(req->wLength);
        if (in_len > wlen) in_len = wlen;
        (void)write(ep0, in_data, in_len);
    } else if (le16toh(req->wLength) == 0) {
        (void)read(ep0, &dummy, 0);
    } else {
        uint8_t sink[64];
        size_t want = le16toh(req->wLength);
        if (want > sizeof(sink)) want = sizeof(sink);
        (void)read(ep0, sink, want);
    }
}

/* Handle FunctionFS control events (ENABLE/DISABLE/UNBIND/SETUP) on ep0. */
static void *ep0_thread(void *arg) {
    msc_ctx_t *ctx = (msc_ctx_t *)arg;
    struct usb_functionfs_event ev;

    while (!ctx->stop) {
        ssize_t n = read(ctx->ep0_fd, &ev, sizeof(ev));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            break;
        }
        if ((size_t)n < sizeof(ev)) continue;

        switch (ev.type) {
        case FUNCTIONFS_BIND:
            msc_log(ctx, "ffs bind");
            break;
        case FUNCTIONFS_ENABLE:
            pthread_mutex_lock(&ctx->lock);
            ctx->usb_online = 1;
            ctx->usb_reset_gen++;
            /* Detect negotiated endpoint packet size if supported by kernel */
            struct usb_endpoint_descriptor desc;
            if (ioctl(ctx->ep_in_fd, FUNCTIONFS_ENDPOINT_DESC, &desc) == 0) {
                uint16_t mp = le16toh(desc.wMaxPacketSize) & 0x07FFU;
                if (mp > 0) ctx->max_packet = mp;
            }
            pthread_mutex_unlock(&ctx->lock);
            state_write(ctx, "online", "1\n");
            msc_log(ctx, "ffs enable (maxpacket=%u)", ctx->max_packet);
            break;
        case FUNCTIONFS_DISABLE:
        case FUNCTIONFS_UNBIND:
            pthread_mutex_lock(&ctx->lock);
            ctx->usb_online = 0;
            ctx->usb_reset_gen++;
            pthread_mutex_unlock(&ctx->lock);
            state_write(ctx, "online", "0\n");
            msc_log(ctx, "ffs %s", ev.type == FUNCTIONFS_DISABLE ? "disable" : "unbind");
            break;
        case FUNCTIONFS_SETUP: {
            const struct usb_ctrlrequest *req = &ev.u.setup;
            if (req->bRequestType == 0xA1U && req->bRequest == BOT_REQ_GET_MAX_LUN &&
                le16toh(req->wValue) == 0 && le16toh(req->wLength) >= 1) {
                uint8_t max_lun = (uint8_t)(ctx->num_luns > 0 ? ctx->num_luns - 1 : 0);
                ep0_complete_setup(ctx->ep0_fd, req, 1, &max_lun, 1);
                msc_log(ctx, "Get Max LUN -> %u", max_lun);
            } else if (req->bRequestType == 0x21U && req->bRequest == BOT_REQ_RESET &&
                       le16toh(req->wValue) == 0 && le16toh(req->wLength) == 0) {
                pthread_mutex_lock(&ctx->lock);
                ctx->usb_reset_gen++;
                pthread_mutex_unlock(&ctx->lock);
                ep0_complete_setup(ctx->ep0_fd, req, 1, NULL, 0);
                msc_log(ctx, "BOT Mass Storage Reset");
            } else {
                ep0_complete_setup(ctx->ep0_fd, req, 0, NULL, 0);
            }
            break;
        }
        default:
            break;
        }
    }
    return NULL;
}

/* Pad or drain any unused host-expected transfer bytes so BOT stays aligned. */
static int align_bot_residue(int ep_in, int ep_out, msc_dir_t dir, uint32_t expected,
                             uint32_t done, uint16_t max_packet, uint8_t *scratch,
                             uint32_t *residue_out) {
    if (done >= expected) {
        *residue_out = 0;
        return 0;
    }
    *residue_out = expected - done;
    if (dir == DIR_IN) {
        /* Sending a short packet (or ZLP on exact max_packet multiple) ends host IN URB cleanly. */
        if (done == 0 || (done % max_packet) == 0) {
            uint8_t z = 0;
            if (write(ep_in, &z, 0) < 0 && errno != EAGAIN) return -1;
        }
    } else if (dir == DIR_OUT) {
        uint32_t rem = expected - done;
        while (rem > 0) {
            size_t chunk = rem > MSC_IO_BUF_SIZE ? MSC_IO_BUF_SIZE : rem;
            if (ffs_read_exact(ep_out, scratch, chunk) < 0) return -1;
            rem -= (uint32_t)chunk;
        }
    }
    return 0;
}

/* Per-window throughput: one log line per 5 s of active block I/O, so a slow
 * sync can be told apart from the USB transport, the backing store and FUA
 * cache flushes without a per-command log. */
struct msc_io_stats {
    uint64_t since_ms, cmd_ns, disk_ns, fsync_ns;
    uint64_t rd_bytes, wr_bytes, small_cmds;
    uint32_t cmds, fua;
};
static struct msc_io_stats g_io_stats;

static uint64_t msc_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void msc_stats_line(msc_ctx_t *ctx, uint64_t now_ns) {
    uint64_t now_ms = now_ns / 1000000ULL;
    if (!g_io_stats.since_ms) g_io_stats.since_ms = now_ms;
    if (!g_io_stats.cmds || now_ms - g_io_stats.since_ms < 5000ULL) return;
    uint64_t span_ms = now_ms - g_io_stats.since_ms;
    msc_log(ctx, "io %u cmds (%llu small) in %llu ms: read %llu KiB, write %llu KiB, "
            "cmd %llu ms, disk %llu ms, FUA %u / %llu ms",
            g_io_stats.cmds, (unsigned long long)g_io_stats.small_cmds,
            (unsigned long long)span_ms,
            (unsigned long long)(g_io_stats.rd_bytes / 1024ULL),
            (unsigned long long)(g_io_stats.wr_bytes / 1024ULL),
            (unsigned long long)(g_io_stats.cmd_ns / 1000000ULL),
            (unsigned long long)(g_io_stats.disk_ns / 1000000ULL),
            g_io_stats.fua, (unsigned long long)(g_io_stats.fsync_ns / 1000000ULL));
    g_io_stats = (struct msc_io_stats){ .since_ms = now_ms };
}

/* Main Bulk-Only Transport worker executing CBW -> Data -> CSW transactions. */
static void run_bot_loop(msc_ctx_t *ctx) {
    uint8_t *io_buf = malloc(MSC_IO_BUF_SIZE);
    if (!io_buf) return;
    g_io_stats = (struct msc_io_stats){ .since_ms = msc_mono_ns() / 1000000ULL };

    while (!ctx->stop) {
        if (ctx->reload_checkpoint) {
            ctx->reload_checkpoint = 0;
            load_checkpoint(ctx);
        }

        uint8_t cbw[BOT_CBW_SIZE];
        ssize_t n = read(ctx->ep_out_fd, cbw, sizeof(cbw));
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == ESHUTDOWN || errno == EAGAIN) {
                usleep(20000);
                continue;
            }
            usleep(50000);
            continue;
        }
        if (n != (ssize_t)BOT_CBW_SIZE || le32_rd(cbw) != BOT_CBW_SIGNATURE) {
            msc_log(ctx, "invalid CBW (%zd bytes)", n);
            continue;
        }

        uint64_t cmd_t0 = msc_mono_ns();
        uint32_t tag = le32_rd(cbw + 4);
        uint32_t xfer_len = le32_rd(cbw + 8);
        uint8_t flags = cbw[12];
        uint8_t lun_idx = cbw[13] & 0x0FU;
        uint8_t cdb_len = cbw[14] & 0x1FU;
        const uint8_t *cdb = cbw + 15;
        if (cdb_len == 0 || cdb_len > 16) cdb_len = 16;

        uint8_t csw_status = BOT_CSW_GOOD;
        uint32_t residue = xfer_len;
        msc_dir_t host_dir = (xfer_len == 0) ? DIR_NONE
                           : ((flags & BOT_CBW_FLAG_IN) ? DIR_IN : DIR_OUT);

        msc_dir_t cmd_dir = DIR_NONE;
        uint32_t data_len = 0;
        int is_rw = 0;
        uint64_t rw_lba = 0;
        uint32_t rw_blocks = 0;
        uint8_t small_rsp[512];

        int scsi_rc = scsi_prepare_cmd(ctx, (int)lun_idx, cdb, cdb_len, &cmd_dir,
                                       small_rsp, &data_len, &is_rw, &rw_lba, &rw_blocks);
        uint16_t mp = ctx->max_packet ? ctx->max_packet : 512U;

        if (scsi_rc != 0) {
            csw_status = BOT_CSW_FAIL;
            if (xfer_len > 0) {
                (void)align_bot_residue(ctx->ep_in_fd, ctx->ep_out_fd, host_dir,
                                        xfer_len, 0, mp, io_buf, &residue);
            }
        } else if (cmd_dir != DIR_NONE && host_dir != cmd_dir) {
            csw_status = BOT_CSW_PHASE_ERROR;
            if (xfer_len > 0) {
                (void)align_bot_residue(ctx->ep_in_fd, ctx->ep_out_fd, host_dir,
                                        xfer_len, 0, mp, io_buf, &residue);
            }
        } else if (!is_rw) {
            uint32_t actual = data_len < xfer_len ? data_len : xfer_len;
            if (cmd_dir == DIR_IN && actual > 0) {
                if (ffs_write_exact(ctx->ep_in_fd, small_rsp, actual) < 0) continue;
            } else if (cmd_dir == DIR_OUT && actual > 0) {
                if (ffs_read_exact(ctx->ep_out_fd, io_buf,
                                   actual > MSC_IO_BUF_SIZE ? MSC_IO_BUF_SIZE : actual) < 0) {
                    continue;
                }
            }
            if (align_bot_residue(ctx->ep_in_fd, ctx->ep_out_fd, host_dir,
                                  xfer_len, actual, mp, io_buf, &residue) < 0) {
                continue;
            }
        } else {
            msc_lun_t *lun = &ctx->luns[lun_idx];
            uint64_t total_bytes = (uint64_t)rw_blocks * lun->sector_size;
            uint32_t target = (total_bytes < xfer_len) ? (uint32_t)total_bytes : xfer_len;
            uint32_t done = 0;
            uint64_t off = rw_lba * lun->sector_size;
            int io_err = 0;

            while (done < target) {
                size_t chunk = target - done;
                if (chunk > MSC_IO_BUF_SIZE) chunk = MSC_IO_BUF_SIZE;
                if (chunk < 32U * 1024U) g_io_stats.small_cmds++;
                uint64_t disk_t0 = msc_mono_ns();
                if (cmd_dir == DIR_IN) {
                    if (lun_pread_all(lun, io_buf, chunk, off + done) < 0) {
                        set_sense(lun, SK_MEDIUM_ERROR, ASC_READ_ERROR, 0x00);
                        io_err = 1;
                        break;
                    }
                    g_io_stats.disk_ns += msc_mono_ns() - disk_t0;
                    if (ffs_write_exact(ctx->ep_in_fd, io_buf, chunk) < 0) {
                        io_err = 2;
                        break;
                    }
                } else {
                    if (ffs_read_exact(ctx->ep_out_fd, io_buf, chunk) < 0) {
                        io_err = 2;
                        break;
                    }
                    disk_t0 = msc_mono_ns();
                    if (lun_pwrite_all(lun, io_buf, chunk, off + done) < 0) {
                        set_sense(lun, SK_MEDIUM_ERROR, ASC_WRITE_ERROR, 0x00);
                        io_err = 1;
                        break;
                    }
                    g_io_stats.disk_ns += msc_mono_ns() - disk_t0;
                }
                done += (uint32_t)chunk;
            }
            if (io_err == 2) continue;
            if (io_err == 1) csw_status = BOT_CSW_FAIL;
            else if (cmd_dir == DIR_OUT && (cdb[1] & 0x08U)) {
                uint64_t fs_t0 = msc_mono_ns();
                (void)fdatasync(lun->fd);
                g_io_stats.fsync_ns += msc_mono_ns() - fs_t0;
                g_io_stats.fua++;
            }
            if (cmd_dir == DIR_IN) g_io_stats.rd_bytes += done;
            else g_io_stats.wr_bytes += done;
            state_touch_io(ctx);
            if (align_bot_residue(ctx->ep_in_fd, ctx->ep_out_fd, host_dir,
                                  xfer_len, done, mp, io_buf, &residue) < 0) {
                continue;
            }
        }

        uint8_t csw[BOT_CSW_SIZE];
        put_le32(csw, BOT_CSW_SIGNATURE);
        put_le32(csw + 4, tag);
        put_le32(csw + 8, residue);
        csw[12] = csw_status;
        (void)ffs_write_exact(ctx->ep_in_fd, csw, sizeof(csw));
        uint64_t cmd_t1 = msc_mono_ns();
        g_io_stats.cmds++;
        g_io_stats.cmd_ns += cmd_t1 - cmd_t0;
        msc_stats_line(ctx, cmd_t1);
    }
    free(io_buf);
}

static void usage(void) {
    fprintf(stderr,
            "Usage: podium-msc --ffs DIR [--state DIR] [--vendor STR] [--product STR]\n"
            "                  [--rev STR] [--serial STR] [--guid HEX]\n"
            "                  [--checkpoint XML] [--log PATH] --lun SPEC ...\n"
            "SPEC: PATH[:ro][:ipod|:disk][:label=TEXT] or none:ipod\n");
}

int main(int argc, char **argv) {
    memset(&g_msc, 0, sizeof(g_msc));
    g_msc.ep0_fd = -1;
    g_msc.ep_in_fd = -1;
    g_msc.ep_out_fd = -1;
    g_msc.max_packet = 512U;
    pthread_mutex_init(&g_msc.lock, NULL);
    snprintf(g_msc.state_dir, sizeof(g_msc.state_dir), "/run/podium-msc");
    snprintf(g_msc.log_path, sizeof(g_msc.log_path), "/data/podium/logs/msc.log");
    copy_padded(g_msc.vendor, 8, "Apple   ");
    copy_padded(g_msc.product, 16, "iPod            ");
    copy_padded(g_msc.rev, 4, "1.62");

    const char *lun_specs[MSC_MAX_LUNS];
    int lun_spec_count = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--ffs") == 0 && i + 1 < argc) {
            snprintf(g_msc.ffs_dir, sizeof(g_msc.ffs_dir), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
            snprintf(g_msc.state_dir, sizeof(g_msc.state_dir), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) {
            snprintf(g_msc.log_path, sizeof(g_msc.log_path), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--vendor") == 0 && i + 1 < argc) {
            copy_padded(g_msc.vendor, 8, argv[++i]);
        } else if (strcmp(argv[i], "--product") == 0 && i + 1 < argc) {
            copy_padded(g_msc.product, 16, argv[++i]);
        } else if (strcmp(argv[i], "--rev") == 0 && i + 1 < argc) {
            copy_padded(g_msc.rev, 4, argv[++i]);
        } else if (strcmp(argv[i], "--serial") == 0 && i + 1 < argc) {
            snprintf(g_msc.serial, sizeof(g_msc.serial), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--guid") == 0 && i + 1 < argc) {
            snprintf(g_msc.guid, sizeof(g_msc.guid), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--checkpoint") == 0 && i + 1 < argc) {
            snprintf(g_msc.checkpoint_path, sizeof(g_msc.checkpoint_path), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--lun") == 0 && i + 1 < argc) {
            if (lun_spec_count >= MSC_MAX_LUNS) {
                fprintf(stderr, "podium-msc: too many --lun arguments (max %d)\n", MSC_MAX_LUNS);
                return 2;
            }
            lun_specs[lun_spec_count++] = argv[++i];
        } else {
            usage();
            return 2;
        }
    }

    if (!g_msc.ffs_dir[0] || lun_spec_count == 0) {
        usage();
        return 2;
    }

    (void)mkdir(g_msc.state_dir, 0755);
    for (int i = 0; i < lun_spec_count; i++) {
        if (parse_lun_spec(&g_msc, i, lun_specs[i]) != 0) {
            fprintf(stderr, "podium-msc: invalid or unreadable --lun %s\n", lun_specs[i]);
            return 1;
        }
        state_sync_eject(&g_msc, i);
    }
    g_msc.num_luns = lun_spec_count;
    load_checkpoint(&g_msc);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    if (ffs_init_ep0(&g_msc) != 0) return 1;

    char pid_str[32];
    snprintf(pid_str, sizeof(pid_str), "%d\n", (int)getpid());
    state_write(&g_msc, "pid", pid_str);
    state_write(&g_msc, "online", "0\n");
    state_write(&g_msc, "ready", "1\n");

    pthread_t ep0_tid;
    if (pthread_create(&ep0_tid, NULL, ep0_thread, &g_msc) != 0) {
        return 1;
    }
    run_bot_loop(&g_msc);

    g_msc.stop = 1;
    pthread_cancel(ep0_tid);
    pthread_join(ep0_tid, NULL);

    for (int i = 0; i < g_msc.num_luns; i++) {
        if (g_msc.luns[i].fd >= 0) close(g_msc.luns[i].fd);
    }
    if (g_msc.ep_in_fd >= 0) close(g_msc.ep_in_fd);
    if (g_msc.ep_out_fd >= 0) close(g_msc.ep_out_fd);
    if (g_msc.ep0_fd >= 0) close(g_msc.ep0_fd);
    return 0;
}

#endif /* PODIUM_MSC_TEST */
