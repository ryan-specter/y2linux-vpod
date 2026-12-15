/* The USB device the Classic firmware presents: one mass-storage function, one
 * LUN, over the DWC2 core in dev_dwc2.c.
 *
 * Every host-visible identity field comes from data the guest firmware carries
 * (file offsets into the Reprise body, 10,719,044 bytes, as shipped):
 *   device descriptor template ....... 0x9e3b27  12 01 00 02 00 00 00 40 ac 05 ..
 *   vendor id ........................ 0x967e4   ac 05 00 00
 *   product id 0x1261 (Classic) ...... 0x9680c   61 12 00 00
 *   manufacturer string "Apple Inc." . 0x967e8
 *   product string "iPod" ............ 0x967cc
 *   interface class/subclass/proto ... 0xa1d590  09 04 00 00 02 08 06 50 00
 *   bulk endpoints 0x83 IN, 0x02 OUT . 0xa1d596  07 05 83 02 / 07 05 02 02
 * The device descriptor's product id and configuration count are placeholders
 * in that template (0x1200 / 0xff) which the guest's stack patches at run time;
 * the model takes them from the guest's own product-id table instead (0x9680c
 * among the ids 0x1202..0x1290 that table names). The
 * string table stores ASCII and the guest's stack widens it to UTF-16 on the
 * wire, which is what happens here too.
 */
#include "usb_classic.h"

#include "dev_dwc2.h"
#include "s5l8702.h"

#include <string.h>

#define EP_BULK_IN  0x83u
#define EP_BULK_OUT 0x02u

static uint8_t  device_desc[18];
static uint8_t  config_desc[32];
static uint8_t  str_desc[4][64];
static unsigned str_len[4];
static int      configured;

/* Bulk-only transport state: one command in flight at a time. */
static struct {
    uint8_t  cbw[31];
    unsigned cbw_len;
    uint32_t tag;
    uint32_t data_len;
    uint32_t sent;                  /* bytes transferred in the data stage */
    uint32_t out_rem;               /* OUT data bytes still expected from host */
    int      dir_in;
    uint32_t lba, nleft;            /* blocks still to move */
    uint8_t  blk[4096];
    unsigned blk_len;
    uint8_t  status;                /* CSW status: 0 good, 1 failed */
    int      need_zlp;              /* end short/failed exact-multiple IN stage */
    int      finished;
} m;

static int ejected;
static uint8_t sense_key, sense_asc, sense_ascq;

static void set_sense(uint8_t key, uint8_t asc, uint8_t ascq)
{
    sense_key = key;
    sense_asc = asc;
    sense_ascq = ascq;
}

/* Queue up to m.data_len bytes of an IN data reply so the device never babbles
 * past dCBWDataTransferLength and CSW residue stays exact. */
static void send_in_clamped(const uint8_t *buf, uint32_t actual)
{
    uint32_t n = actual < m.data_len ? actual : m.data_len;
    if (n)
        dwc2_device_in(EP_BULK_IN, buf, n);
    m.sent = n;
}

/* Widen ASCII to a USB string descriptor: length, type, UTF-16LE text. */
static void set_string(unsigned i, const char *s)
{
    unsigned n = (unsigned)strlen(s), k;
    if (n > 31)
        n = 31;
    str_desc[i][0] = (uint8_t)(2 + 2 * n);
    str_desc[i][1] = 3;
    for (k = 0; k < n; k++) {
        str_desc[i][2 + 2 * k] = (uint8_t)s[k];
        str_desc[i][3 + 2 * k] = 0;
    }
    str_len[i] = str_desc[i][0];
}

/* Build the descriptor set once, from the guest's values. */
static void build_descriptors(void)
{
    static const uint8_t dev[18] = {
        18, 1, 0x00, 0x02, 0x00, 0x00, 0x00, 64,     /* 0x9e3b27 template */
        0xac, 0x05,                                  /* vendor 0x05ac        */
        (uint8_t)(USB_CLASSIC_PID & 0xff), (uint8_t)(USB_CLASSIC_PID >> 8),
        0x00, 0x12,                                  /* bcdDevice 0x1200     */
        1, 2, 3, 1                                   /* strings, 1 config    */
    };
    /* The guest's own config template (body 0x9e3b14) carries 0xc0 and 0xfa
     * for these two fields: self-powered, 500 mA. Its wTotalLength and
     * interface count are left zero there and filled at run time, the same way
     * the device descriptor's product id and config count are, so these two
     * bytes are the guest's own declaration and the model keeps them. */
    static const uint8_t cfg[32] = {
        9, 2, 32, 0, 1, 1, 0, 0xc0, 0xfa,            /* config, 500 mA       */
        9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,          /* 0xa1d590             */
        7, 5, EP_BULK_IN, 2, 0x00, 0x02, 0,          /* 512-byte bulk IN     */
        7, 5, EP_BULK_OUT, 2, 0x00, 0x02, 0,         /* 512-byte bulk OUT    */
    };
    memcpy(device_desc, dev, sizeof device_desc);
    memcpy(config_desc, cfg, sizeof config_desc);
    str_desc[0][0] = 4;
    str_desc[0][1] = 3;
    str_desc[0][2] = 0x09;                           /* English (US)         */
    str_desc[0][3] = 0x04;
    str_len[0] = 4;
    set_string(1, "Apple Inc.");                     /* 0x967e8 */
    set_string(2, "iPod");                           /* 0x967cc */
    /* A real Classic reports the FireWire GUID here, not the printed serial
     * (ioreg of JOHNJ 2026-12-11: "USB Serial Number" = 000A2700137F2820). */
    set_string(3, s5l8702_guid());
}

uint16_t usb_classic_vid(void) { return (uint16_t)(device_desc[8] | device_desc[9] << 8); }
uint16_t usb_classic_pid(void) { return (uint16_t)(device_desc[10] | device_desc[11] << 8); }
const char *usb_classic_manufacturer(void) { return "Apple Inc."; }
const char *usb_classic_product(void) { return "iPod"; }
uint32_t usb_classic_block_bytes(void) { return s5l8702_disk_block_bytes(); }
uint32_t usb_classic_blocks(void) { return (uint32_t)s5l8702_disk_blocks(); }
int usb_classic_ejected(void) { return ejected; }

/* Answer a device request; anything the function does not implement stalls. */
static void handle_setup(const uint8_t s[8])
{
    unsigned type = s[1], index = s[2];
    uint16_t wValue = (uint16_t)(s[2] | s[3] << 8);
    uint16_t wLength = (uint16_t)(s[6] | s[7] << 8);

    if (!device_desc[0])
        build_descriptors();

    switch (type) {
    case 6:                                          /* GET_DESCRIPTOR */
        if (s[0] == 0x80) {
            unsigned hi = wValue >> 8;
            if (hi == 1) {
                dwc2_device_in(0, device_desc, sizeof device_desc);
                return;
            }
            if (hi == 2) {
                dwc2_device_in(0, config_desc, sizeof config_desc);
                return;
            }
            if (hi == 3 && index < 4) {
                dwc2_device_in(0, str_desc[index], str_len[index]);
                return;
            }
        }
        break;
    case 5:                                          /* SET_ADDRESS */
        if (s[0] == 0x00) {
            dwc2_device_status();
            return;
        }
        break;
    case 9:                                          /* SET_CONFIGURATION */
        if (s[0] == 0x00) {
            configured = wValue != 0;
            if (configured) {
                ejected = 0;
                set_sense(0, 0, 0);
            }
            dwc2_host_set_configured(configured);
            memset(&m, 0, sizeof m);
            dwc2_device_status();
            return;
        }
        break;
    case 8:                                          /* GET_CONFIGURATION */
        if (s[0] == 0x80) {
            uint8_t v = configured ? 1 : 0;
            dwc2_device_in(0, &v, 1);
            return;
        }
        break;
    case 10: {                                       /* GET_INTERFACE */
        uint8_t v = 0;
        if (s[0] == 0x81) {
            dwc2_device_in(0, &v, 1);
            return;
        }
        break;
    }
    case 11:                                         /* SET_INTERFACE */
        if (s[0] == 0x01) {
            dwc2_device_status();
            return;
        }
        break;
    case 0: {                                        /* GET_STATUS */
        uint8_t v[2] = { 0, 0 };
        if (s[0] == 0x80 || s[0] == 0x82) {
            dwc2_device_in(0, v, 2);
            return;
        }
        break;
    }
    case 1:                                          /* CLEAR_FEATURE */
        if (s[0] == 0x02) {
            dwc2_device_status();
            return;
        }
        break;
    case 3:                                          /* SET_FEATURE */
        if (s[0] == 0x02) {
            dwc2_device_status();
            return;
        }
        break;
    case 0xfe: {                                     /* Get Max LUN */
        uint8_t v = 0;                               /* max LUN index 0 (one LUN) */
        if (s[0] == 0xa1) {
            dwc2_device_in(0, &v, 1);
            return;
        }
        break;
    }
    case 0xff:                                       /* Bulk-Only Reset */
        if (s[0] == 0x21) {
            memset(&m, 0, sizeof m);
            dwc2_device_status();
            return;
        }
        break;
    default:
        break;
    }
    (void)wLength;
    dwc2_device_stall();
}

/* Step the command in flight: queue the next block of the read the host asked
 * for, and the command status once the data stage is over. */
static void command_step(void)
{
    uint32_t bytes = s5l8702_disk_block_bytes();

    if (m.cbw_len != 31)
        return;
    if (!m.dir_in && (m.nleft || m.out_rem))
        return;                                      /* write data still arriving */
    if (m.dir_in && m.nleft) {
        if (dwc2_device_in_pending(EP_BULK_IN))
            return;                                  /* host has not taken it */
        s5l8702_disk_read(m.lba++, 1, m.blk);
        dwc2_device_in(EP_BULK_IN, m.blk, bytes);
        m.sent += bytes;
        m.nleft--;
        if (!m.nleft && m.sent < m.data_len && (m.sent % DWC2_PKT_MAX) == 0)
            m.need_zlp = 1;
        return;
    }
    if (dwc2_device_in_pending(EP_BULK_IN) || m.finished)
        return;
    if (m.need_zlp) {
        /* Let the host's next IN poll observe the zero-length short packet
         * ending the data phase before queueing the CSW. */
        m.need_zlp = 0;
        return;
    }
    {
        uint32_t residue = m.data_len > m.sent ? m.data_len - m.sent : 0;
        uint8_t csw[13];
        memset(csw, 0, sizeof csw);
        csw[0] = 'U'; csw[1] = 'S'; csw[2] = 'B'; csw[3] = 'S';
        memcpy(csw + 4, &m.tag, 4);
        csw[8]  = (uint8_t)residue;
        csw[9]  = (uint8_t)(residue >> 8);
        csw[10] = (uint8_t)(residue >> 16);
        csw[11] = (uint8_t)(residue >> 24);
        csw[12] = m.status;
        m.finished = 1;
        m.cbw_len = 0;                               /* ready for the next CBW */
        dwc2_device_in(EP_BULK_IN, csw, sizeof csw);
    }
}

/* Execute the command in m.cbw; leave the data stage for the steps below. */
static void exec_cbw(void)
{
    const uint8_t *cdb = m.cbw + 15;
    uint32_t blocks = ((uint32_t)cdb[7] << 8) | cdb[8];
    uint32_t block_bytes = s5l8702_disk_block_bytes();
    uint32_t nblocks = (uint32_t)s5l8702_disk_blocks();
    uint32_t cap = m.data_len / block_bytes;

    m.finished = 0;
    m.blk_len = 0;
    m.status = 0;
    m.sent = 0;
    m.out_rem = 0;
    m.need_zlp = 0;
    switch (cdb[0]) {
    case 0x00:                                       /* TEST UNIT READY */
        m.nleft = 0;
        m.dir_in = 1;
        if (ejected) {
            m.status = 1;
            set_sense(0x02, 0x3a, 0x00);             /* NOT READY: MEDIUM NOT PRESENT */
        } else {
            set_sense(0x00, 0x00, 0x00);
        }
        break;
    case 0x1b:                                       /* START STOP UNIT */
        /* CDB[4]: bit 1 = LoEj, bit 0 = Start. LoEj=1, Start=0 ejects the medium. */
        if ((cdb[4] & 0x03u) == 0x02u)
            ejected = 1;
        else if ((cdb[4] & 0x03u) == 0x03u)
            ejected = 0;
        m.nleft = 0;
        m.dir_in = 1;
        set_sense(0x00, 0x00, 0x00);
        break;
    case 0x1e:                                       /* PREVENT ALLOW */
        m.nleft = 0;
        m.dir_in = 1;
        break;
    case 0x35:                                       /* SYNCHRONIZE CACHE */
        m.nleft = 0;
        m.dir_in = 1;
        if (ejected) {
            m.status = 1;
            set_sense(0x02, 0x3a, 0x00);
        }
        break;
    case 0x03: {                                     /* REQUEST SENSE */
        uint8_t sense[18];
        memset(sense, 0, sizeof sense);
        sense[0] = 0x70;
        sense[2] = sense_key;
        sense[7] = 0x0a;
        sense[12] = sense_asc;
        sense[13] = sense_ascq;
        send_in_clamped(sense, sizeof sense);
        set_sense(0x00, 0x00, 0x00);
        m.nleft = 0;
        m.dir_in = 1;                                /* command_step() sends the CSW */
        break;
    }
    case 0x12: {                                     /* INQUIRY */
        uint8_t inq[36];
        unsigned i;
        memset(inq, 0, sizeof inq);
        if (cdb[1] & 1) {                            /* EVPD: pages 0 and 0x80 */
            if (cdb[2] == 0x00) {
                inq[0] = 0x00;
                inq[1] = 0x00;
                inq[2] = 0x00;
                inq[3] = 2;
                inq[4] = 0x00;
                inq[5] = 0x80;
                send_in_clamped(inq, 6);
            } else if (cdb[2] == 0x80) {
                const char *serial = s5l8702_serial();
                unsigned n = (unsigned)strlen(serial);
                if (n > 30)
                    n = 30;
                inq[1] = 0x80;
                inq[3] = (uint8_t)n;
                for (i = 0; i < n; i++)
                    inq[4 + i] = (uint8_t)serial[i];
                send_in_clamped(inq, 4 + n);
            } else {
                m.status = 1;
                set_sense(0x05, 0x24, 0x00);         /* INVALID FIELD IN CDB */
            }
        } else {
            inq[0] = 0x00;                           /* direct access, removable */
            inq[1] = 0x80;
            inq[2] = 0x04;                           /* SPC-2 */
            inq[3] = 0x02;
            inq[4] = 31;
            memcpy(inq + 8, "Apple   ", 8);          /* guest 0xfd314 */
            memcpy(inq + 16, "iPod            ", 16); /* guest 0xfd320 */
            memcpy(inq + 32, "1.00", 4);
            send_in_clamped(inq, sizeof inq);
        }
        m.nleft = 0;
        m.dir_in = 1;
        m.finished = 0;
        break;
    }
    case 0x1a: {                                     /* MODE SENSE(6) */
        uint8_t mode[4] = { 3, 0, 0, 0 };
        send_in_clamped(mode, sizeof mode);
        m.nleft = 0;
        m.dir_in = 1;
        break;
    }
    case 0x5a: {                                     /* MODE SENSE(10) */
        uint8_t mode[8] = { 0, 6, 0, 0, 0, 0, 0, 0 };
        send_in_clamped(mode, sizeof mode);
        m.nleft = 0;
        m.dir_in = 1;
        break;
    }
    case 0x25: {                                     /* READ CAPACITY(10) */
        if (ejected) {
            m.status = 1;
            set_sense(0x02, 0x3a, 0x00);
        } else {
            uint8_t rc[8];
            uint32_t last = nblocks ? nblocks - 1 : 0;
            rc[0] = (uint8_t)(last >> 24);
            rc[1] = (uint8_t)(last >> 16);
            rc[2] = (uint8_t)(last >> 8);
            rc[3] = (uint8_t)last;
            rc[4] = (uint8_t)(block_bytes >> 24);
            rc[5] = (uint8_t)(block_bytes >> 16);
            rc[6] = (uint8_t)(block_bytes >> 8);
            rc[7] = (uint8_t)block_bytes;
            send_in_clamped(rc, sizeof rc);
        }
        m.nleft = 0;
        m.dir_in = 1;
        break;
    }
    case 0x9e: {                                     /* READ CAPACITY(16) */
        if (ejected) {
            m.status = 1;
            set_sense(0x02, 0x3a, 0x00);
        } else {
            uint8_t rc[32];
            uint64_t last = nblocks ? nblocks - 1 : 0;
            int i;
            memset(rc, 0, sizeof rc);
            for (i = 0; i < 8; i++)
                rc[i] = (uint8_t)(last >> (8 * (7 - i)));
            for (i = 0; i < 4; i++)
                rc[8 + i] = (uint8_t)(block_bytes >> (8 * (3 - i)));
            send_in_clamped(rc, sizeof rc);
        }
        m.nleft = 0;
        m.dir_in = 1;
        break;
    }
    case 0x28:                                       /* READ(10) */
        m.lba = ((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) |
                ((uint32_t)cdb[4] << 8) | cdb[5];
        m.dir_in = 1;
        if (ejected) {
            m.nleft = 0;
            m.status = 1;
            set_sense(0x02, 0x3a, 0x00);
        } else if (m.lba > nblocks || blocks > nblocks - m.lba) {
            m.nleft = 0;
            m.status = 1;
            set_sense(0x05, 0x21, 0x00);             /* LBA OUT OF RANGE */
        } else {
            m.nleft = blocks < cap ? blocks : cap;
        }
        break;
    case 0x2a:                                       /* WRITE(10) */
        m.lba = ((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) |
                ((uint32_t)cdb[4] << 8) | cdb[5];
        m.dir_in = 0;
        m.out_rem = m.data_len;
        if (ejected) {
            m.nleft = 0;
            m.status = 1;
            set_sense(0x02, 0x3a, 0x00);
        } else if (m.lba > nblocks || blocks > nblocks - m.lba) {
            m.nleft = 0;
            m.status = 1;
            set_sense(0x05, 0x21, 0x00);
        } else {
            m.nleft = blocks < cap ? blocks : cap;
        }
        break;
    default:
        m.nleft = 0;                             /* not implemented: fail it */
        if (!m.dir_in)
            m.out_rem = m.data_len;
        m.status = 1;
        set_sense(0x05, 0x20, 0x00);             /* INVALID COMMAND OPERATION CODE */
        break;
    }
    if (m.dir_in && !m.nleft && m.sent < m.data_len &&
        (m.sent % DWC2_PKT_MAX) == 0)
        m.need_zlp = 1;
}

/* Take one OUT packet of the command block or of a write, and step the command. */
static void service_bulk(void)
{
    uint8_t pkt[DWC2_PKT_MAX];
    uint32_t len = 0, block_bytes = s5l8702_disk_block_bytes();

    if (!configured)
        return;
    while (dwc2_device_take_out(EP_BULK_OUT, pkt, sizeof pkt, &len)) {
        if (m.cbw_len < 31) {
            unsigned n = 31 - m.cbw_len;
            if (n > len)
                n = len;
            memcpy(m.cbw + m.cbw_len, pkt, n);
            m.cbw_len += n;
            if (m.cbw_len < 31)
                continue;
            if (memcmp(m.cbw, "USBC", 4) != 0) {
                memset(&m, 0, sizeof m);             /* not a command block */
                continue;
            }
            memcpy(&m.tag, m.cbw + 4, 4);
            m.data_len = (uint32_t)m.cbw[8] | (uint32_t)m.cbw[9] << 8 |
                         (uint32_t)m.cbw[10] << 16 | (uint32_t)m.cbw[11] << 24;
            m.dir_in = (m.cbw[12] & 0x80) != 0;
            exec_cbw();
            continue;
        }
        if (!m.dir_in && m.out_rem) {                /* write or drain OUT data */
            uint32_t take = len < m.out_rem ? len : m.out_rem;
            uint32_t pos = 0;
            m.out_rem -= take;
            while (take > 0 && m.nleft) {
                unsigned copy = take;
                if (m.blk_len + copy > block_bytes)
                    copy = block_bytes - m.blk_len;
                memcpy(m.blk + m.blk_len, pkt + pos, copy);
                m.blk_len += copy;
                pos += copy;
                take -= copy;
                if (m.blk_len == block_bytes) {
                    s5l8702_disk_write(m.lba++, 1, m.blk);
                    m.sent += block_bytes;
                    m.blk_len = 0;
                    m.nleft--;
                }
            }
            if (!m.out_rem && !m.nleft && !m.blk_len)
                m.finished = 0;                      /* CSW still to go */
        }
    }
    command_step();
}

/* One step of the device function: control requests, then the bulk transport. */
void usb_classic_service(void)
{
    uint8_t setup[8], ep;
    while (dwc2_device_take_setup(setup, &ep))
        handle_setup(setup);
    if (configured)
        service_bulk();
}
