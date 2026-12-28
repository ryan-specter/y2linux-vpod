/*
 * Host unit tests for podium-msc SCSI command set and Apple Checkpoint EVPD.
 */

#define PODIUM_MSC_TEST 1
#include "../podium-msc.c"

#include <assert.h>

static void run_req_sense(msc_ctx_t *ctx, int lun_idx, uint8_t *sense_out) {
    uint8_t cdb[6] = { SCSI_REQUEST_SENSE, 0, 0, 0, 18, 0 };
    uint32_t in_len = 0;
    int rc = podium_msc_test_exec(ctx, lun_idx, cdb, sizeof(cdb), NULL, 0,
                                  sense_out, &in_len);
    assert(rc == 0);
    assert(in_len == 18);
}

/* Build the SAT ATA PASS-THROUGH (16) CDB for the SMART tests. */
static void make_ata16(uint8_t *cdb, uint8_t feature, uint8_t count,
                       uint8_t lba_low, uint8_t lba_mid, uint8_t command) {
    memset(cdb, 0, 16);
    cdb[0] = SCSI_ATA_PASS_THROUGH_16;
    cdb[1] = 4U << 1;          /* PIO data-in */
    cdb[2] = 0x08U | 0x02U;    /* T_DIR, transfer length in COUNT */
    cdb[4] = feature;
    cdb[6] = count;
    cdb[8] = lba_low;
    cdb[10] = lba_mid;
    cdb[13] = 0xA0U;
    cdb[14] = command;
}

/* Assert the SMART page checksum the drive would return. */
static void assert_smart_checksum(const uint8_t *b) {
    uint8_t sum = 0;
    for (int i = 0; i < 511; i++) sum = (uint8_t)(sum + b[i]);
    assert(b[511] == (uint8_t)(0 - sum));
}

/* ATA IDENTIFY checksums 16-bit words, unlike the byte-wise SMART page. */
static void assert_identify_checksum(const uint8_t *b) {
    uint16_t sum = 0;
    for (int i = 0; i < 255; i++) sum = (uint16_t)(sum + le16_rd(b + i * 2));
    assert(le16_rd(b + 510) == (uint16_t)(0 - sum));
}

/*
 * A real FAT32 volume whose iTunesPrefs byte 0x1F says whether the host may
 * mount it. The responder must still answer INQUIRY; only the medium changes.
 */
static void test_disk_use_image(const char *path, int enabled) {
    msc_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    copy_padded(ctx.vendor, 8, "Apple   ");
    copy_padded(ctx.product, 16, "iPod            ");
    copy_padded(ctx.rev, 4, "2.05");
    assert(parse_lun_spec(&ctx, 0, path) == 0);
    ctx.num_luns = 1;

    uint8_t tur[6] = { SCSI_TEST_UNIT_READY, 0 };
    uint32_t len = 0;
    int rc = podium_msc_test_exec(&ctx, 0, tur, sizeof(tur), NULL, 0, NULL, &len);
    if (rc != (enabled ? 0 : 1)) {
        fprintf(stderr, "test-msc: %s expected TUR %d, got %d\n", path, enabled ? 0 : 1, rc);
    }
    assert(rc == (enabled ? 0 : 1));
    if (!enabled) {
        uint8_t sense[18];
        run_req_sense(&ctx, 0, sense);
        assert(sense[2] == SK_NOT_READY && sense[12] == ASC_MEDIUM_NOT_PRESENT);
    }

    uint8_t inquiry[6] = { SCSI_INQUIRY, 0, 0, 0, 36, 0 };
    uint8_t buf[36];
    assert(podium_msc_test_exec(&ctx, 0, inquiry, sizeof(inquiry), NULL, 0, buf, &len) == 0);
    assert(len == 36);
    assert(memcmp(buf + 8, "Apple   iPod            ", 24) == 0);

    if (enabled) {
        uint8_t cap[10] = { SCSI_READ_CAPACITY_10, 0 };
        assert(podium_msc_test_exec(&ctx, 0, cap, sizeof(cap), NULL, 0, buf, &len) == 0);
    }
    close(ctx.luns[0].fd);
}

/* Exercise the SMART/IDENTIFY commands a host health query sends over SAT. */
static void test_smart_commands(msc_ctx_t *ctx) {
    uint8_t cdb[16], buf[512];
    uint32_t len = 0;

    make_ata16(cdb, ATA_SMART_READ_DATA, 1, 0x4F, 0xC2, ATA_SMART);
    assert(podium_msc_test_exec(ctx, 0, cdb, sizeof(cdb), NULL, 0, buf, &len) == 0);
    assert(len == 512);
    assert(buf[362] == 0x02 && buf[363] == 0x00 && (buf[367] & 0x01));
    assert_smart_checksum(buf);

    make_ata16(cdb, 0, 0, 0, 0, ATA_IDENTIFY_DEVICE);
    assert(podium_msc_test_exec(ctx, 0, cdb, sizeof(cdb), NULL, 0, buf, &len) == 0);
    assert(len == 512);
    assert(le16_rd(buf + 434) == 1); /* non-rotating media */
    assert_identify_checksum(buf);

    make_ata16(cdb, ATA_SMART_READ_LOG, 1, 0, 0, ATA_SMART);
    assert(podium_msc_test_exec(ctx, 0, cdb, sizeof(cdb), NULL, 0, buf, &len) == 0);
    assert(len == 512);
    assert_smart_checksum(buf);

    make_ata16(cdb, ATA_SMART_EXEC_OFFLINE, 0, 0, 0, ATA_SMART);
    assert(podium_msc_test_exec(ctx, 0, cdb, sizeof(cdb), NULL, 0, NULL, &len) == 0);
    assert(len == 0);

    make_ata16(cdb, ATA_SMART_RETURN_STATUS, 0, 0, 0, ATA_SMART);
    assert(podium_msc_test_exec(ctx, 0, cdb, sizeof(cdb), NULL, 0, NULL, &len) == 0);
    assert(len == 0);
    setenv("PODIUM_SMART_STATUS", "fail", 1);
    assert(podium_msc_test_exec(ctx, 0, cdb, sizeof(cdb), NULL, 0, NULL, &len) == 1);
    uint8_t sense[18];
    run_req_sense(ctx, 0, sense);
    assert(sense[2] == SK_MEDIUM_ERROR);
    unsetenv("PODIUM_SMART_STATUS");
}

/*
 * A LUN can export a byte range of its backing file with its own logical
 * sector size: the vPod's data-volume export (offset 16 MiB, 4096-byte
 * blocks) must read/write at that offset, report the range capacity, and
 * not inherit the whole-disk firmware guard.
 */
static void test_range_lun(const char *dir) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/range.img", dir);
    uint8_t buf[64 * 512];
    for (size_t i = 0; i < sizeof(buf); i++) buf[i] = (uint8_t)(i * 7 + 3);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    assert(fd >= 0);
    assert(write(fd, buf, sizeof(buf)) == (ssize_t)sizeof(buf));
    close(fd);

    /* A whole-disk MBR at offset 0 with a firmware entry at sector 1; the
     * exported range starts at LBA 16 (8192 bytes) and must be writable. */
    char spec[PATH_MAX + 64];
    snprintf(spec, sizeof(spec), "%s:offset=8192:size=16384:sector=4096:ipod", path);
    msc_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    copy_padded(ctx.vendor, 8, "Apple   ");
    copy_padded(ctx.product, 16, "iPod            ");
    copy_padded(ctx.rev, 4, "1.62");
    assert(parse_lun_spec(&ctx, 0, spec) == 0);
    ctx.num_luns = 1;
    assert(ctx.luns[0].offset == 8192 && ctx.luns[0].range_size == 16384);
    assert(ctx.luns[0].sector_size == 4096 && ctx.luns[0].num_blocks == 4);
    assert(ctx.luns[0].protect_blocks == 0);

    uint8_t cap[10] = { SCSI_READ_CAPACITY_10, 0 };
    uint8_t rsp[512];
    uint32_t len = 0;
    assert(podium_msc_test_exec(&ctx, 0, cap, sizeof(cap), NULL, 0, rsp, &len) == 0);
    assert(len == 8 && be32(rsp) == 3U && be32(rsp + 4) == 4096U);

    uint8_t rd_cdb[10] = { SCSI_READ_10, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
    assert(podium_msc_test_exec(&ctx, 0, rd_cdb, 10, NULL, 0, rsp, &len) == 0);
    assert(len == 4096);
    assert(memcmp(rsp, buf + 8192, 4096) == 0);

    uint8_t wr[4096];
    memset(wr, 0x5A, sizeof(wr));
    uint8_t wr_cdb[10] = { SCSI_WRITE_10, 0, 0, 0, 0, 3, 0, 0, 1, 0 };
    assert(podium_msc_test_exec(&ctx, 0, wr_cdb, 10, wr, sizeof(wr), NULL, NULL) == 0);
    uint8_t back[4096];
    int rfd = open(path, O_RDONLY);
    assert(rfd >= 0);
    assert(pread(rfd, back, sizeof(back), 8192 + 3 * 4096) == (ssize_t)sizeof(back));
    close(rfd);
    assert(memcmp(back, wr, sizeof(wr)) == 0);
    close(ctx.luns[0].fd);

    /* An unsupported sector size or a range past the file is refused. */
    char bad[PATH_MAX + 64];
    snprintf(bad, sizeof(bad), "%s:offset=0:size=4096:sector=1024", path);
    assert(parse_lun_spec(&ctx, 0, bad) != 0);
    snprintf(bad, sizeof(bad), "%s:offset=8192:size=999999999", path);
    assert(parse_lun_spec(&ctx, 0, bad) != 0);
}

int main(void) {
    /* The FunctionFS strings write returns EINVAL if the table has any byte
     * after the last string. The inner language record used to be padded to
     * 14 bytes, leaving one trailing byte; this keeps that regression out. */
    assert(sizeof(struct msc_ffs_strings) == 29);
    assert(offsetof(struct msc_ffs_strings, lang0.str1) == 18);

    char tmpdir[] = "/tmp/podium-msc-test-XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    test_range_lun(tmpdir);

    char lun0_path[PATH_MAX], lun1_path[PATH_MAX], ro_path[PATH_MAX], cp_path[PATH_MAX];
    snprintf(lun0_path, sizeof(lun0_path), "%s/lun0.img", tmpdir);
    snprintf(lun1_path, sizeof(lun1_path), "%s/lun1.img", tmpdir);
    snprintf(ro_path, sizeof(ro_path), "%s/ro.img", tmpdir);
    snprintf(cp_path, sizeof(cp_path), "%s/checkpoint.xml", tmpdir);

    /* Create 64-sector backing files */
    uint8_t zeros[64 * 512];
    memset(zeros, 0, sizeof(zeros));
    for (int i = 0; i < 3; i++) {
        const char *p = i == 0 ? lun0_path : (i == 1 ? lun1_path : ro_path);
        int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        assert(fd >= 0);
        assert(write(fd, zeros, sizeof(zeros)) == (ssize_t)sizeof(zeros));
        close(fd);
    }

    /* A whole-disk APM with an Apple_MDFW range at sector 63. The guard must
     * refuse host writes there while leaving the media sectors writable. */
    int apm_fd = open(lun0_path, O_RDWR);
    assert(apm_fd >= 0);
    uint8_t apm[3 * 512];
    memset(apm, 0, sizeof(apm));
    apm[0] = 'E'; apm[1] = 'R';
    apm[2] = 0; apm[3] = 2;
    apm[512] = 'P'; apm[513] = 'M';
    apm[512 + 4] = 0; apm[512 + 5] = 0; apm[512 + 6] = 0; apm[512 + 7] = 2;
    memcpy(apm + 512 + 48, "Apple_partition_map", 19);
    apm[1024] = 'P'; apm[1025] = 'M';
    apm[1024 + 4] = 0; apm[1024 + 5] = 0; apm[1024 + 6] = 0; apm[1024 + 7] = 2;
    apm[1024 + 8] = 0; apm[1024 + 9] = 0; apm[1024 + 10] = 0; apm[1024 + 11] = 63;
    apm[1024 + 12] = 0; apm[1024 + 13] = 0; apm[1024 + 14] = 0; apm[1024 + 15] = 1;
    memcpy(apm + 1024 + 48, "Apple_MDFW", 10);
    assert(pwrite(apm_fd, apm, sizeof(apm), 0) == (ssize_t)sizeof(apm));
    close(apm_fd);

    /* Windows firmware layout: an MBR type-0 entry at sector 1. It must be
     * protected on the same disk LUN as the APM case. */
    int mbr_fd = open(lun1_path, O_RDWR);
    assert(mbr_fd >= 0);
    uint8_t mbr[512];
    memset(mbr, 0, sizeof(mbr));
    mbr[446 + 4] = 0;                    /* type 0 */
    mbr[446 + 8] = 1;                    /* start LBA */
    mbr[446 + 12] = 1;                   /* one block */
    mbr[510] = 0x55; mbr[511] = 0xAA;
    assert(pwrite(mbr_fd, mbr, sizeof(mbr), 0) == (ssize_t)sizeof(mbr));
    close(mbr_fd);

    /* The range test must not overflow at the top of the 64-bit address
     * space; a malformed map must not turn into a false "no overlap". */
    fwguard_range edge = { UINT64_MAX - 1, 4 };
    assert(fwguard_overlaps(&edge, UINT64_MAX, 1));
    assert(!fwguard_overlaps(&edge, 0, 1));

    /* Multi-page Checkpoint XML (> 248 bytes to span at least 3 EVPD pages) */
    const char *xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "\t<key>BuildID</key>\n\t<integer>20119552</integer>\n"
        "\t<key>FamilyID</key>\n\t<integer>6</integer>\n"
        "\t<key>UpdaterFamilyID</key>\n\t<integer>6</integer>\n"
        "\t<key>FireWireGUID</key>\n\t<string>000A270002ABCDEF</string>\n"
        "\t<key>ProductType</key>\n\t<string>iPod Video</string>\n"
        "\t<key>SerialNumber</key>\n\t<string>8K912ABC9ZS</string>\n"
        "\t<key>VisibleBuildID</key>\n\t<string>1.3</string>\n"
        "\t<key>VolumeFormat</key>\n\t<string>FAT32</string>\n"
        "</dict>\n"
        "</plist>\n";
    int cpfd = open(cp_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    assert(cpfd >= 0);
    assert(write(cpfd, xml, strlen(xml)) == (ssize_t)strlen(xml));
    close(cpfd);

    msc_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    snprintf(ctx.state_dir, sizeof(ctx.state_dir), "%s", tmpdir);
    snprintf(ctx.serial, sizeof(ctx.serial), "8K912ABC9ZS");
    snprintf(ctx.guid, sizeof(ctx.guid), "000A270002ABCDEF");
    snprintf(ctx.checkpoint_path, sizeof(ctx.checkpoint_path), "%s", cp_path);
    copy_padded(ctx.vendor, 8, "Apple   ");
    copy_padded(ctx.product, 16, "iPod            ");
    copy_padded(ctx.rev, 4, "1.62");

    char spec0[PATH_MAX + 32], spec1[PATH_MAX + 32], spec2[PATH_MAX + 32];
    snprintf(spec0, sizeof(spec0), "%s:ipod", lun0_path);
    snprintf(spec1, sizeof(spec1), "%s:disk:label=Y2Linux", lun1_path);
    snprintf(spec2, sizeof(spec2), "%s:ro:disk:label=ReadOnly", ro_path);
    assert(parse_lun_spec(&ctx, 0, spec0) == 0);
    assert(parse_lun_spec(&ctx, 1, spec1) == 0);
    assert(parse_lun_spec(&ctx, 2, spec2) == 0);
    ctx.num_luns = 3;
    load_checkpoint(&ctx);
    assert(ctx.checkpoint_len == strlen(xml));

    /* Two+ LUNs => Get Max LUN is num_luns - 1 */
    assert(ctx.num_luns - 1 == 2);

    /* 1. Standard INQUIRY on LUN0 and LUN1 */
    uint8_t inq_cdb[6] = { SCSI_INQUIRY, 0, 0, 0, 36, 0 };
    uint8_t buf[512];
    uint32_t in_len = 0;
    assert(podium_msc_test_exec(&ctx, 0, inq_cdb, 6, NULL, 0, buf, &in_len) == 0);
    assert(in_len == 36);
    assert(memcmp(buf + 8, "Apple   iPod            ", 24) == 0);

    assert(podium_msc_test_exec(&ctx, 1, inq_cdb, 6, NULL, 0, buf, &in_len) == 0);
    assert(in_len == 36);
    assert(memcmp(buf + 8, "Y2Linux Y2Linux         ", 24) == 0);

    /* 2. Checkpoint EVPD 0xC0 + 0xC2+ reassembly on LUN0 */
    uint8_t c0_cdb[6] = { SCSI_INQUIRY, 0x01, 0xC0, 0x00, 0xFF, 0 };
    assert(podium_msc_test_exec(&ctx, 0, c0_cdb, 6, NULL, 0, buf, &in_len) == 0);
    uint8_t page_count = buf[3];
    assert(page_count >= 2 && page_count <= 0x3E);
    assert(in_len == (uint32_t)(4 + page_count));

    char reassembled[CHECKPOINT_MAX_BYTES + 1];
    size_t rpos = 0;
    for (uint8_t i = 0; i < page_count; i++) {
        uint8_t pcode = buf[4 + i];
        assert(pcode == (uint8_t)(0xC2 + i));
        uint8_t pc_cdb[6] = { SCSI_INQUIRY, 0x01, pcode, 0x00, 0xFF, 0 };
        uint8_t pbuf[512];
        uint32_t plen = 0;
        assert(podium_msc_test_exec(&ctx, 0, pc_cdb, 6, NULL, 0, pbuf, &plen) == 0);
        assert(pbuf[1] == pcode);
        assert(pbuf[3] < 0xFC);
        assert(plen == (uint32_t)(4 + pbuf[3]));
        memcpy(reassembled + rpos, pbuf + 4, pbuf[3]);
        rpos += pbuf[3];
    }
    reassembled[rpos] = '\0';
    assert(rpos == strlen(xml));
    assert(memcmp(reassembled, xml, rpos) == 0);

    /* Verify Checkpoint pages do NOT exist on disk LUN1 */
    assert(podium_msc_test_exec(&ctx, 1, c0_cdb, 6, NULL, 0, buf, &in_len) == 1);
    uint8_t sense[18];
    run_req_sense(&ctx, 1, sense);
    assert(sense[2] == SK_ILLEGAL_REQUEST && sense[12] == ASC_INVALID_FIELD_CDB);

    /* 3. READ CAPACITY(10) and WRITE(10) -> READ(10) */
    uint8_t cap_cdb[10] = { SCSI_READ_CAPACITY_10, 0 };
    assert(podium_msc_test_exec(&ctx, 0, cap_cdb, 10, NULL, 0, buf, &in_len) == 0);
    assert(in_len == 8);
    assert(be32(buf) == 63U && be32(buf + 4) == 512U);

    uint8_t sec_wr[512], sec_rd[512];
    for (size_t i = 0; i < sizeof(sec_wr); i++) sec_wr[i] = (uint8_t)(i ^ 0xA5U);
    uint8_t wr_cdb[10] = { SCSI_WRITE_10, 0, 0, 0, 0, 5, 0, 0, 1, 0 };
    assert(podium_msc_test_exec(&ctx, 0, wr_cdb, 10, sec_wr, 512, NULL, NULL) == 0);

    uint8_t rd_cdb[10] = { SCSI_READ_10, 0, 0, 0, 0, 5, 0, 0, 1, 0 };
    assert(podium_msc_test_exec(&ctx, 0, rd_cdb, 10, NULL, 0, sec_rd, &in_len) == 0);
    assert(in_len == 512);
    assert(memcmp(sec_wr, sec_rd, 512) == 0);

    /* A host write into the APM firmware range is refused, not wrapped or
     * allowed to overwrite the firmware during a media-volume erase. */
    uint8_t fw_cdb[10] = { SCSI_WRITE_10, 0, 0, 0, 0, 63, 0, 0, 1, 0 };
    assert(podium_msc_test_exec(&ctx, 0, fw_cdb, 10, sec_wr, 512, NULL, NULL) == 1);
    run_req_sense(&ctx, 0, sense);
    assert(sense[2] == SK_DATA_PROTECT && sense[12] == ASC_WRITE_PROTECTED);
    uint8_t mbr_fw_cdb[10] = { SCSI_WRITE_10, 0, 0, 0, 0, 1, 0, 0, 1, 0 };
    assert(podium_msc_test_exec(&ctx, 1, mbr_fw_cdb, 10, sec_wr, 512, NULL, NULL) == 1);
    run_req_sense(&ctx, 1, sense);
    assert(sense[2] == SK_DATA_PROTECT && sense[12] == ASC_WRITE_PROTECTED);

    /* 4. MODE SENSE(10) WP bit and RO WRITE protection on LUN2 */
    uint8_t ms10_cdb[10] = { SCSI_MODE_SENSE_10, 0, 0x3F, 0, 0, 0, 0, 0, 64, 0 };
    assert(podium_msc_test_exec(&ctx, 2, ms10_cdb, 10, NULL, 0, buf, &in_len) == 0);
    assert(in_len >= 8);
    assert((buf[3] & 0x80U) == 0x80U);
    assert(podium_msc_test_exec(&ctx, 0, ms10_cdb, 10, NULL, 0, buf, &in_len) == 0);
    assert((buf[3] & 0x80U) == 0x00U);

    assert(podium_msc_test_exec(&ctx, 2, wr_cdb, 10, sec_wr, 512, NULL, NULL) == 1);
    run_req_sense(&ctx, 2, sense);
    assert(sense[2] == SK_DATA_PROTECT && sense[12] == ASC_WRITE_PROTECTED);

    /* 5. Eject via START STOP UNIT sets ejected-lun0 and TUR fails 02/3A/00.
     * macOS sends Start=0 with LoEj=0 (0x00); Linux sends LoEj=1 (0x02). */
    char ej_file[PATH_MAX];
    snprintf(ej_file, sizeof(ej_file), "%s/ejected-lun0", tmpdir);
    uint8_t tur_cdb[6] = { SCSI_TEST_UNIT_READY, 0 };
    uint8_t eject_cdb[6] = { SCSI_START_STOP_UNIT, 0, 0, 0, 0x02, 0 }; /* LoEj=1, Start=0 */
    assert(podium_msc_test_exec(&ctx, 0, eject_cdb, 6, NULL, 0, NULL, NULL) == 0);
    assert(access(ej_file, F_OK) == 0);
    assert(podium_msc_test_exec(&ctx, 0, tur_cdb, 6, NULL, 0, NULL, NULL) == 1);
    run_req_sense(&ctx, 0, sense);
    assert(sense[2] == SK_NOT_READY && sense[12] == ASC_MEDIUM_NOT_PRESENT);

    uint8_t load_cdb[6] = { SCSI_START_STOP_UNIT, 0, 0, 0, 0x01, 0 }; /* Start=1 */
    assert(podium_msc_test_exec(&ctx, 0, load_cdb, 6, NULL, 0, NULL, NULL) == 0);
    assert(access(ej_file, F_OK) != 0);
    assert(podium_msc_test_exec(&ctx, 0, tur_cdb, 6, NULL, 0, NULL, NULL) == 0);

    uint8_t mac_eject_cdb[6] = { SCSI_START_STOP_UNIT, 0, 0, 0, 0x00, 0 }; /* LoEj=0, Start=0 */
    assert(podium_msc_test_exec(&ctx, 0, mac_eject_cdb, 6, NULL, 0, NULL, NULL) == 0);
    assert(access(ej_file, F_OK) == 0);
    assert(podium_msc_test_exec(&ctx, 0, tur_cdb, 6, NULL, 0, NULL, NULL) == 1);
    run_req_sense(&ctx, 0, sense);
    assert(sense[2] == SK_NOT_READY && sense[12] == ASC_MEDIUM_NOT_PRESENT);

    /* 6. A short Classic checkpoint expands to the full guest Checkpoint.
     * macOS AMPDevicesAgent fails to authenticate an iPod Classic served the
     * 3115-byte identity-only XML (no AudioCodecs) in Alternative USB mode. */
    {
        char short_path[PATH_MAX], hfs_path[PATH_MAX];
        snprintf(short_path, sizeof(short_path), "%s/classic-short.xml", tmpdir);
        const char *short_xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<plist version=\"1.0\">\n<dict>\n"
            "\t<key>FamilyID</key>\n\t<integer>11</integer>\n"
            "\t<key>FireWireGUID</key>\n\t<string>000A2700AABBCCDD</string>\n"
            "\t<key>ModelNumStr</key>\n\t<string>MB565</string>\n"
            "\t<key>ProductType</key>\n\t<string>iPod Classic</string>\n"
            "\t<key>SerialNumber</key>\n\t<string>TEST1234567</string>\n"
            "\t<key>UpdaterFamilyID</key>\n\t<integer>38</integer>\n"
            "\t<key>VisibleBuildID</key>\n\t<string>2.0.5</string>\n"
            "\t<key>VolumeFormat</key>\n\t<string>FAT32</string>\n"
            "</dict>\n</plist>\n";
        int sfd = open(short_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        assert(sfd >= 0);
        assert(write(sfd, short_xml, strlen(short_xml)) == (ssize_t)strlen(short_xml));
        close(sfd);

        msc_ctx_t cctx;
        memset(&cctx, 0, sizeof(cctx));
        copy_padded(cctx.vendor, 8, "Apple   ");
        copy_padded(cctx.product, 16, "iPod            ");
        copy_padded(cctx.rev, 4, "1.62");
        snprintf(cctx.checkpoint_path, sizeof(cctx.checkpoint_path), "%s", short_path);
        load_checkpoint(&cctx);
        assert(cctx.checkpoint_len > 10000);
        assert(cctx.checkpoint_len <= CHECKPOINT_MAX_BYTES);
        char *full = malloc(cctx.checkpoint_len + 1);
        assert(full != NULL);
        memcpy(full, cctx.checkpoint, cctx.checkpoint_len);
        full[cctx.checkpoint_len] = '\0';
        assert(strstr(full, "<key>AudioCodecs</key>") != NULL);
        assert(strstr(full, "<string>TEST1234567</string>") != NULL);
        assert(strstr(full, "<string>000A2700AABBCCDD</string>") != NULL);
        assert(strstr(full, "<key>VolumeFormat</key>\n<string>FAT32</string>") != NULL);
        assert(checkpoint_page_count(&cctx) == 53);
        free(full);

        /* Without VolumeFormat, an HFS+ backing volume selects HFS+. */
        snprintf(hfs_path, sizeof(hfs_path), "%s/classic-hfs.img", tmpdir);
        int hfd = open(hfs_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        assert(hfd >= 0);
        assert(ftruncate(hfd, 8192) == 0);
        uint8_t hdr[2] = { 'H', '+' };
        assert(pwrite(hfd, hdr, sizeof(hdr), 1024) == (ssize_t)sizeof(hdr));
        close(hfd);
        char nofmt_path[PATH_MAX];
        snprintf(nofmt_path, sizeof(nofmt_path), "%s/classic-short-nofmt.xml", tmpdir);
        const char *nofmt_xml =
            "<plist><dict><key>ProductType</key><string>iPod Classic</string>"
            "<key>FamilyID</key><integer>11</integer>"
            "<key>SerialNumber</key><string>TEST1234567</string>"
            "</dict></plist>";
        int nfd = open(nofmt_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        assert(nfd >= 0);
        assert(write(nfd, nofmt_xml, strlen(nofmt_xml)) == (ssize_t)strlen(nofmt_xml));
        close(nfd);
        msc_ctx_t hctx;
        memset(&hctx, 0, sizeof(hctx));
        copy_padded(hctx.vendor, 8, "Apple   ");
        copy_padded(hctx.product, 16, "iPod            ");
        snprintf(hctx.checkpoint_path, sizeof(hctx.checkpoint_path), "%s", nofmt_path);
        char hspec[PATH_MAX + 16];
        snprintf(hspec, sizeof(hspec), "%s:ipod", hfs_path);
        assert(parse_lun_spec(&hctx, 0, hspec) == 0);
        hctx.num_luns = 1;
        load_checkpoint(&hctx);
        full = malloc(hctx.checkpoint_len + 1);
        assert(full != NULL);
        memcpy(full, hctx.checkpoint, hctx.checkpoint_len);
        full[hctx.checkpoint_len] = '\0';
        assert(strstr(full, "<key>VolumeFormat</key>\n<string>HFS+</string>") != NULL);
        free(full);
        close(hctx.luns[0].fd);
    }

    /* Re-emit reassembled Checkpoint XML for Python plistlib check if requested */
    test_smart_commands(&ctx);
    const char *prefs_on = getenv("PODIUM_TEST_PREFS_ENABLED");
    const char *prefs_off = getenv("PODIUM_TEST_PREFS_DISABLED");
    if (prefs_on && *prefs_on) test_disk_use_image(prefs_on, 1);
    if (prefs_off && *prefs_off) test_disk_use_image(prefs_off, 0);

    const char *plist_out = getenv("TEST_MSC_PLIST_OUT");
    if (plist_out && *plist_out) {
        int fd = open(plist_out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        assert(fd >= 0);
        assert(write(fd, reassembled, rpos) == (ssize_t)rpos);
        close(fd);
    }

    for (int i = 0; i < ctx.num_luns; i++) close(ctx.luns[i].fd);
    printf("test-msc: c unit checks ok (checkpoint pages=%u bytes=%zu)\n",
           page_count, rpos);
    return 0;
}
