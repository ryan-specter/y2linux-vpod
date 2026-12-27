/* Host test: the iPod Classic's DWC2 core behind the runner's USB bridge
 * (firmware/runner/usb_bridge_dwc2.c).
 *
 * The test plays both ends against the real core model (dev_dwc2.c):
 *   - the guest's driver, by writing the core's registers and placing bytes
 *     in a fake guest memory the core's DMA reads and writes;
 *   - the bridge, by calling the controller ops the adapter installs, and by
 *     recording the answers the adapter gives through usb_bridge_*().
 *
 * It checks the contract a computer depends on: the pull-up reaches the
 * bridge, a SETUP waits until the guest has handled the bus reset, a read's
 * answer is the guest's own bytes (in more than one packet too), the status
 * stage reaches the guest, a write without data is acknowledged, a stall
 * refuses the request, bulk OUT bytes land in the buffer the guest armed
 * (also when they arrived first), bulk IN completes only when the computer has
 * taken it, a bulk stall reaches the bridge, and the core's interrupt line
 * follows the guest's acknowledgement down - but is never driven with no cable.
 */
#include "dev_dwc2.h"
#include "usb_bridge.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the guest's memory, which the core's DMA reaches ---- */
static uint8_t mem[0x10000];

static void dma(uint32_t addr, uint8_t *buf, uint32_t len, int to_guest)
{
    assert(addr + len <= sizeof mem);
    if (to_guest)
        memcpy(mem + addr, buf, len);
    else
        memcpy(buf, mem + addr, len);
}

/* ---- what the adapter tells the bridge ---- */
static const struct usb_bridge_controller *ops;
static int run_calls, run_last;
static int ctrl_in_n, ctrl_ack_n, ctrl_stall_n;
static uint8_t ctrl_in_data[4096];
static uint32_t ctrl_in_len;
static int ep_write_n, ep_write_ep;
static uint8_t ep_write_data[512];
static uint32_t ep_write_len;
static uint32_t ep_write_lens[64];
static uint8_t ep_write_stream[524288];
static uint32_t ep_write_stream_len;
static uint32_t cbw_in_len, cbw_in_seq;
static int ep_read_n, ep_read_ep;
static uint32_t ep_read_max;
static int ep_stall_n, ep_stall_ep, ep_stall_in, ep_stall_on;
static int irq_level = -1, irq_calls;

void usb_bridge_set_controller(const struct usb_bridge_controller *c) { ops = c; }
void usb_bridge_guest_run(int run) { run_calls++; run_last = run; }
static unsigned last_token;
static unsigned want_token;
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len)
{
    ctrl_in_n++;
    ctrl_in_len = len;
    memcpy(ctrl_in_data, data, len);
}
void usb_bridge_ctrl_ack(void) { ctrl_ack_n++; }
void usb_bridge_ctrl_stall(void) { ctrl_stall_n++; }
void usb_bridge_ctrl_in_tok(unsigned token, const uint8_t *data, uint32_t len)
{
    last_token = token;
    assert(token == want_token);
    usb_bridge_ctrl_in(data, len);
}
void usb_bridge_ctrl_ack_tok(unsigned token)
{
    last_token = token;
    assert(token == want_token);
    usb_bridge_ctrl_ack();
}
void usb_bridge_ctrl_stall_tok(unsigned token)
{
    last_token = token;
    assert(token == want_token);
    usb_bridge_ctrl_stall();
}
void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len, const uint32_t *chunks, int n)
{
    assert(n == 1 && chunks[0] == len);
    if (ep_write_n < 64)
        ep_write_lens[ep_write_n] = len;
    ep_write_n++;
    ep_write_ep = ep;
    ep_write_len = len;
    if (len && len <= sizeof ep_write_data)
        memcpy(ep_write_data, data, len);
    if (ep_write_stream_len + len <= sizeof ep_write_stream) {
        memcpy(ep_write_stream + ep_write_stream_len, data, len);
        ep_write_stream_len += len;
    }
    free(data);
}
void usb_bridge_cbw_in_phase(uint32_t *len, uint32_t *seq)
{
    *len = cbw_in_len;
    *seq = cbw_in_seq;
}
void usb_bridge_ep_read(int ep, uint32_t max) { ep_read_n++; ep_read_ep = ep; ep_read_max = max; }
void usb_bridge_ep_stall(int ep, int in, int stalled)
{
    ep_stall_n++;
    ep_stall_ep = ep;
    ep_stall_in = in;
    ep_stall_on = stalled;
}
void usb_bridge_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* ---- what dev_dwc2.c needs from the machine ---- */
uint32_t dev_access_pc(void) { return 0; }
uint32_t dev_access_lr(void) { return 0; }
void usb_classic_service(void) {}

static void irq(int level) { irq_level = level; irq_calls++; }

/* ---- the guest's driver ---- */
static void wr(uint32_t off, uint32_t v) { assert(dwc2_mem_write(off, v, 4) == 1); }
static uint32_t rd(uint32_t off)
{
    uint32_t v = 0;

    assert(dwc2_mem_read(off, &v) == 1);
    return v;
}

#define GOTGCTL  0x000
#define GAHBCFG  0x008
#define GINTSTS  0x014
#define GINTMSK  0x018
#define DCTL     0x804
#define DIEPMSK  0x810
#define DOEPMSK  0x814
#define DAINTMSK 0x81c
#define DIEPCTL(n)  (0x900 + 0x20 * (n))
#define DIEPINT(n)  (0x908 + 0x20 * (n))
#define DIEPTSIZ(n) (0x910 + 0x20 * (n))
#define DIEPDMA(n)  (0x914 + 0x20 * (n))
#define DOEPCTL(n)  (0xb00 + 0x20 * (n))
#define DOEPINT(n)  (0xb08 + 0x20 * (n))
#define DOEPTSIZ(n) (0xb10 + 0x20 * (n))
#define DOEPDMA(n)  (0xb14 + 0x20 * (n))
#define EPENA    (1u << 31)
#define STALL    (1u << 21)
#define USBRST   (1u << 12)
#define ENUMDNE  (1u << 13)
#define XFERCOMP 1u
#define EP0_SETUP_BUF 0x1000u   /* where the guest asks for setups */
#define SETUP_AT EP0_SETUP_BUF  /* the core writes a setup at the armed address */

/* The guest arms endpoint 0 for the next SETUP (three setups, 24 bytes). */
static void arm_ep0_out(void)
{
    wr(DOEPDMA(0), EP0_SETUP_BUF);
    wr(DOEPTSIZ(0), (3u << 29) | (1u << 19) | 24u);
    wr(DOEPCTL(0), EPENA);
}

/* The guest sends `len` bytes from `at` on IN endpoint `ep`. */
static void send_in(unsigned ep, uint32_t at, const void *bytes, uint32_t len)
{
    if (len)
        memcpy(mem + at, bytes, len);
    wr(DIEPDMA(ep), at);
    wr(DIEPTSIZ(ep), (1u << 19) | len);
    wr(DIEPCTL(ep), EPENA | (ep ? 64u : 0u));
}

static unsigned next_token;
static void setup(uint8_t type, uint8_t req, uint16_t val, uint16_t len, int local)
{
    uint8_t s[8] = { type, req, (uint8_t)val, (uint8_t)(val >> 8), 0, 0,
                     (uint8_t)len, (uint8_t)(len >> 8) };

    want_token = ++next_token;
    ops->setup(s, NULL, 0, local, want_token);
    ops->service();
}

int main(void)
{
    static const uint8_t dev_desc[18] = { 18, 1, 0, 2, 0, 0, 0, 64, 0xac, 5, 0x61, 0x12,
                                          1, 0, 1, 2, 3, 1 };
    uint8_t cfg[100];
    unsigned delivered;
    int i;

    dwc2_reset();
    dwc2_set_dma(dma);
    dwc2_set_irq(irq);
    usb_bridge_dwc2_install();
    assert(ops);

    /* No cable: the guest's own init raises nothing on the line. */
    wr(GAHBCFG, 1u << 5);                       /* internal DMA */
    wr(GINTMSK, USBRST | ENUMDNE | (1u << 18) | (1u << 19));
    wr(DIEPMSK, XFERCOMP);
    wr(DOEPMSK, XFERCOMP | (1u << 3));
    wr(DAINTMSK, 0x00030003u);                  /* IN/OUT endpoints 0 and 1 */
    wr(DCTL, 2u);                               /* soft disconnect: core raises USBRST */
    assert(irq_calls == 0);
    printf("no cable: the line is never driven\n");

    /* The pull-up reaches the bridge, once per change. */
    wr(DCTL, 0u);
    wr(DCTL, 0u);
    assert(run_calls == 1 && run_last == 1);
    printf("pull-up: guest_run(1) once\n");

    /* Not attached yet: an IN arm stays the model's own business. */
    send_in(1, 0x4000, "x", 1);
    assert(ep_write_n == 0);
    wr(DIEPCTL(1), 0);
    wr(DIEPINT(1), 0xffu);

    /* The bridge takes the port: VBUS reaches the core. */
    ops->connect(1);
    assert(ops->connected() == 1);
    assert(rd(GOTGCTL) & (1u << 19));
    wr(GINTSTS, 0xffffffffu);                   /* the guest clears what is left */
    assert(irq_level == 0);

    /* Bus reset, then the bridge's own SET_ADDRESS: held until the guest has
     * handled the reset and re-armed endpoint 0. */
    ops->reset();
    assert(irq_level == 1);
    delivered = dwc2_setups_delivered();
    setup(0x00, 5, 1, 0, 1);
    assert(dwc2_setups_delivered() == delivered);
    wr(GINTSTS, USBRST | ENUMDNE);
    assert(irq_level == 0);
    assert(dwc2_setups_delivered() == delivered);
    arm_ep0_out();
    ops->service();
    assert(dwc2_setups_delivered() == delivered + 1);
    assert(mem[SETUP_AT] == 0x00 && mem[SETUP_AT + 1] == 5);
    assert(irq_level == 1);
    printf("reset: SET_ADDRESS waited for the guest's re-arm\n");
    wr(DOEPINT(0), 0xffu);
    assert(irq_level == 0);

    /* The guest acknowledges SET_ADDRESS; it was the bridge's own request. */
    send_in(0, 0x2000, NULL, 0);
    assert(ctrl_ack_n == 0 && ctrl_in_n == 0);
    assert(rd(DIEPINT(0)) & XFERCOMP);
    wr(DIEPINT(0), 0xffu);

    /* GET_DESCRIPTOR(device): the guest's own 18 bytes go to the computer. */
    setup(0x80, 6, 0x0100, 64, 0);
    assert(dwc2_setups_delivered() == delivered + 2);
    wr(DOEPINT(0), 0xffu);
    send_in(0, 0x2000, dev_desc, sizeof dev_desc);
    assert(ctrl_in_n == 1 && ctrl_in_len == 18 && !memcmp(ctrl_in_data, dev_desc, 18));
    assert(!(rd(DIEPCTL(0)) & EPENA) && (rd(DIEPINT(0)) & XFERCOMP));
    wr(DIEPINT(0), 0xffu);
    /* ... and the status packet reaches the guest when it re-arms. */
    arm_ep0_out();
    assert(rd(DOEPINT(0)) & XFERCOMP);
    wr(DOEPINT(0), 0xffu);
    printf("read: 18 descriptor bytes from guest memory, status delivered\n");

    /* A read longer than one packet: 64 + 36 bytes are one answer. */
    for (i = 0; i < (int)sizeof cfg; i++)
        cfg[i] = (uint8_t)i;
    setup(0x80, 6, 0x0200, sizeof cfg, 0);
    wr(DOEPINT(0), 0xffu);
    send_in(0, 0x2000, cfg, 64);
    assert(ctrl_in_n == 1);
    send_in(0, 0x2100, cfg + 64, 36);
    assert(ctrl_in_n == 2 && ctrl_in_len == 100 && !memcmp(ctrl_in_data, cfg, 100));
    arm_ep0_out();
    wr(DOEPINT(0), 0xffu);
    wr(DIEPINT(0), 0xffu);
    printf("read: two packets, one 100-byte answer\n");

    /* A driver that serves IN before OUT in one interrupt pass (Rockbox's): it
     * takes the data stage's completion and arms the status stage by clearing
     * NAK on an endpoint that is still enabled, and only then reads endpoint 0
     * OUT. A computer already has its answer by then and sends its next request
     * at once. The runner hands requests over between the guest's register
     * accesses, so that request must wait: seen together with the status
     * packet's completion, the driver takes the request first and then finds a
     * completion that belongs to no stage, and stops with a panic. */
    {
        const uint32_t cnak = 1u << 26, snak = 1u << 27, one_setup = 1u << 29 | 1u << 19 | 64u;
        const int reads = ctrl_in_n, acks = ctrl_ack_n;    /* the checks below count from here */

        delivered = dwc2_setups_delivered();
        wr(DOEPDMA(0), EP0_SETUP_BUF);
        wr(DOEPTSIZ(0), one_setup);
        wr(DOEPCTL(0), rd(DOEPCTL(0)) | EPENA | snak);
        setup(0x80, 6, 0x0100, 18, 0);
        assert(rd(DOEPINT(0)) == 8u);           /* SETUP */
        wr(DOEPINT(0), 8u);
        wr(DOEPDMA(0), EP0_SETUP_BUF);          /* armed again for the next one */
        wr(DOEPTSIZ(0), one_setup);
        wr(DOEPCTL(0), rd(DOEPCTL(0)) | EPENA | snak);
        send_in(0, 0x2000, dev_desc, sizeof dev_desc);
        setup(0x80, 6, 0x0303, 2, 0);           /* the computer's next question */
        assert(rd(DIEPINT(0)) == XFERCOMP);     /* the interrupt pass: IN first ... */
        ops->service();
        wr(DIEPINT(0), XFERCOMP);
        ops->service();
        wr(DOEPCTL(0), rd(DOEPCTL(0)) | cnak);  /* ... arms the status stage ... */
        ops->service();
        assert(rd(DOEPINT(0)) == XFERCOMP);     /* ... and sees the status alone */
        assert(dwc2_setups_delivered() == delivered + 1);
        wr(DOEPINT(0), XFERCOMP);
        ops->service();
        assert(dwc2_setups_delivered() == delivered + 2);
        assert(rd(DOEPINT(0)) == 8u && mem[SETUP_AT + 2] == 3 && mem[SETUP_AT + 6] == 2);
        wr(DOEPINT(0), 8u);
        send_in(0, 0x2000, "\x34\x03", 2);
        wr(DIEPINT(0), XFERCOMP);
        wr(DOEPINT(0), XFERCOMP);

        /* The same for a request without data: its status goes IN, and the next
         * request waits until the driver has taken that completion. */
        setup(0x00, 9, 1, 0, 0);
        wr(DOEPINT(0), 8u);
        send_in(0, 0x2000, NULL, 0);
        delivered = dwc2_setups_delivered();
        setup(0x80, 6, 0x0303, 2, 0);
        assert(rd(DIEPINT(0)) == XFERCOMP && dwc2_setups_delivered() == delivered);
        wr(DIEPINT(0), XFERCOMP);
        ops->service();
        assert(rd(DOEPINT(0)) == 8u && dwc2_setups_delivered() == delivered + 1);
        wr(DOEPINT(0), 8u);
        send_in(0, 0x2000, "\x34\x03", 2);
        wr(DIEPINT(0), XFERCOMP);
        wr(DOEPINT(0), XFERCOMP);
        ctrl_in_n = reads;
        ctrl_ack_n = acks;
        printf("next request: held until the guest has taken the last completion\n");
    }

    /* RepriseOS/OSOS leave endpoint 0 OUT armed from the SETUP handler and do
     * not re-arm it after a multi-packet read before the status arrives. The
     * 149-byte configuration descriptor is followed by the host's local power
     * request and SET_CONFIGURATION. The status must go into the existing arm,
     * and the next SETUP must follow once the guest has cleared it
     * (measured on the Y2: SET_CONFIGURATION waited for the 5 s host timeout). */
    {
        static uint8_t longcfg[149];
        unsigned before;

        for (i = 0; i < (int)sizeof longcfg; i++)
            longcfg[i] = (uint8_t)(i * 3 + 1);
        setup(0x80, 6, 0x0200, 149, 0);
        wr(DOEPINT(0), 0xffu);
        arm_ep0_out();                   /* the setup handler's existing arm */
        wr(DOEPINT(0), 0xffu);
        send_in(0, 0x2000, longcfg, 64);
        send_in(0, 0x2100, longcfg + 64, 64);
        send_in(0, 0x2200, longcfg + 128, 21);
        assert(ctrl_in_n == 3 && ctrl_in_len == 149 &&
               !memcmp(ctrl_in_data, longcfg, sizeof longcfg));
        assert(rd(DOEPINT(0)) & XFERCOMP); /* status into the existing arm */
        wr(DOEPINT(0), 0xffu);           /* guest handles the status */
        wr(DIEPINT(0), 0xffu);
        before = dwc2_setups_delivered();
        setup(0x00, 5, 2, 0, 1);         /* bridge's next request */
        assert(dwc2_setups_delivered() == before + 1);
        assert(mem[SETUP_AT] == 0x00 && mem[SETUP_AT + 1] == 5);
        send_in(0, 0x2000, NULL, 0);     /* guest acknowledges it */
        wr(DIEPINT(0), 0xffu);
    }
    printf("read: status sent into existing EP0 arm; next SETUP delivered\n");

    /* SET_CONFIGURATION: no data stage, the guest's status is the answer. */
    setup(0x00, 9, 1, 0, 0);
    wr(DOEPINT(0), 0xffu);
    send_in(0, 0x2000, NULL, 0);
    assert(ctrl_ack_n == 1);
    wr(DIEPINT(0), 0xffu);

    /* A request the guest refuses with a stall. */
    setup(0xa1, 0xfe, 0, 1, 0);
    wr(DOEPINT(0), 0xffu);
    wr(DIEPCTL(0), STALL);
    assert(ctrl_stall_n == 1);
    wr(DIEPCTL(0), 0);
    printf("write: acknowledged; refused request: stalled\n");

    /* Bulk OUT that arrives before the guest armed: it waits, then lands. */
    {
        static const uint8_t cbw[31] = { 'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 2, 0, 0,
                                         0x80, 0, 10, 0x28 };

        ops->ep_done(1, 0, cbw, sizeof cbw);
        wr(DOEPDMA(1), 0x3000);
        wr(DOEPTSIZ(1), (8u << 19) | 512u);
        wr(DOEPCTL(1), EPENA | 64u);
        assert(!memcmp(mem + 0x3000, cbw, sizeof cbw));
        assert(rd(DOEPINT(1)) & XFERCOMP);
        assert((rd(DOEPTSIZ(1)) & 0x7ffffu) == 512u - 31u);
        assert(ep_read_n == 0);
        wr(DOEPINT(1), 0xffu);
        /* The next arm with nothing queued asks the bridge for the bytes. */
        wr(DOEPTSIZ(1), (8u << 19) | 512u);
        wr(DOEPCTL(1), EPENA | 64u);
        assert(ep_read_n == 1 && ep_read_ep == 1 && ep_read_max == 512u);
    }
    printf("bulk OUT: queued command block landed at the armed buffer\n");

    /* Bulk IN: the core takes the bytes into its FIFO at the arm, so the
     * guest's transfer completes then; the computer's side still finishes
     * the job without a second completion. */
    {
        static const uint8_t csw[13] = { 'U', 'S', 'B', 'S', 1, 0, 0, 0, 0, 0, 0, 0, 0 };

        send_in(1, 0x4000, csw, sizeof csw);
        assert(ep_write_n == 1 && ep_write_ep == 1 && ep_write_len == 13);
        assert(!memcmp(ep_write_data, csw, 13));
        assert((rd(DIEPINT(1)) & XFERCOMP) && !(rd(DIEPCTL(1)) & EPENA));
        assert(irq_level == 1);
        ops->ep_done(1, 1, NULL, 13);
        wr(DIEPINT(1), 0xffu);
        wr(DOEPINT(1), 0xffu);
        assert(irq_level == 0);
    }
    printf("bulk IN: completed at the arm, line followed the ack\n");

    /* A read larger than one full-speed transfer: the guest splits 12288 bytes
     * into 960-byte transfers (like a Mac's 3 x 4 KiB FAT READ(10)). The bridge
     * must hold the partial transfers and send the whole stage as one UDC
     * request, then the status block as its own short transfer. Sending one
     * request per 512 bytes cost 5.7 ms per command on the host. */
    {
        static uint8_t data[12288];
        static const uint8_t csw[13] = { 'U', 'S', 'B', 'S', 2, 0, 0, 0, 0, 0, 0, 0, 0 };
        int base = ep_write_n;
        uint32_t s0 = ep_write_stream_len;

        for (i = 0; i < (int)sizeof data; i++) data[i] = (uint8_t)(i * 7 + 3);
        cbw_in_seq++;
        cbw_in_len = sizeof data;
        for (uint32_t off = 0, n; off < sizeof data; off += n) {
            n = sizeof data - off < 960 ? (uint32_t)(sizeof data - off) : 960;
            send_in(1, 0x4000, data + off, n);
            assert((rd(DIEPINT(1)) & XFERCOMP) && !(rd(DIEPCTL(1)) & EPENA));
            wr(DIEPINT(1), 0xffu);
            /* Partial transfers are held: no UDC request before the stage ends. */
            if (off + n < sizeof data) assert(ep_write_n == base);
            ops->ep_done(1, 1, NULL, n);   /* the computer read what was flushed */
        }
        assert(ep_write_n == base + 1 && ep_write_lens[base] == sizeof data);
        assert(ep_write_stream_len - s0 == sizeof data);
        assert(!memcmp(ep_write_stream + s0, data, sizeof data));
        /* the status block follows as its own short transfer */
        send_in(1, 0x4000, csw, sizeof csw);
        assert(ep_write_len == 13 && ep_write_lens[ep_write_n - 1] == 13);
        assert(!memcmp(ep_write_data, csw, 13));
        wr(DIEPINT(1), 0xffu);
        ops->ep_done(1, 1, NULL, 13);
    }
    printf("bulk IN: 12288 bytes in 960-byte guest transfers sent as one segment\n");

    /* A 128 KiB SCSI read (the Mac's READ(10) of 32 blocks) arrives as
     * 960-byte guest transfers; the whole stage goes to the host as one
     * request, not eight 16 KiB ones. */
    {
        static uint8_t data[131072];
        static const uint8_t csw[13] = { 'U', 'S', 'B', 'S', 4, 0, 0, 0, 0, 0, 0, 0, 0 };
        int base = ep_write_n;
        uint32_t s0 = ep_write_stream_len;

        for (i = 0; i < (int)sizeof data; i++) data[i] = (uint8_t)(i * 13 + 5);
        cbw_in_seq++;
        cbw_in_len = sizeof data;
        for (uint32_t off = 0, n; off < sizeof data; off += n) {
            n = sizeof data - off < 960 ? (uint32_t)(sizeof data - off) : 960;
            send_in(1, 0x4000, data + off, n);
            assert((rd(DIEPINT(1)) & XFERCOMP) && !(rd(DIEPCTL(1)) & EPENA));
            wr(DIEPINT(1), 0xffu);
            if (off + n < sizeof data) assert(ep_write_n == base);
            ops->ep_done(1, 1, NULL, n);
        }
        assert(ep_write_n == base + 1 && ep_write_lens[base] == sizeof data);
        assert(ep_write_stream_len - s0 == sizeof data);
        assert(!memcmp(ep_write_stream + s0, data, sizeof data));
        send_in(1, 0x4000, csw, sizeof csw);
        assert(ep_write_n == base + 2 && ep_write_len == 13);
        assert(!memcmp(ep_write_data, csw, 13));
        wr(DIEPINT(1), 0xffu);
        ops->ep_done(1, 1, NULL, 13);
    }
    printf("bulk IN: 128 KiB in 960-byte guest transfers sent as one segment\n");

    /* A stage larger than the segment cap (192 KiB): two requests, in order. */
    {
        static uint8_t data[196608];
        int base = ep_write_n;
        uint32_t s0 = ep_write_stream_len;

        for (i = 0; i < (int)sizeof data; i++) data[i] = (uint8_t)(i * 5 + 9);
        cbw_in_seq++;
        cbw_in_len = sizeof data;
        for (uint32_t off = 0, n; off < sizeof data; off += n) {
            n = sizeof data - off < 960 ? (uint32_t)(sizeof data - off) : 960;
            send_in(1, 0x4000, data + off, n);
            assert((rd(DIEPINT(1)) & XFERCOMP) && !(rd(DIEPCTL(1)) & EPENA));
            wr(DIEPINT(1), 0xffu);
            ops->ep_done(1, 1, NULL, n);
        }
        assert(ep_write_n == base + 2);
        assert(ep_write_lens[base] == 131072 && ep_write_lens[base + 1] == 65536);
        assert(ep_write_stream_len - s0 == sizeof data);
        assert(!memcmp(ep_write_stream + s0, data, sizeof data));
    }
    printf("bulk IN: 192 KiB split into 128 KiB + 64 KiB segments\n");

    /* An answer shorter than the computer's allocation (INQUIRY page: 252 of
     * 255): the guest's short transfer ends the data stage; the 13-byte
     * status block must then go out as its own transfer, not as its tail. */
    {
        static uint8_t page[252];
        static const uint8_t csw[13] = { 'U', 'S', 'B', 'S', 3, 0, 0, 0, 0, 0, 0, 0, 0 };
        int base = ep_write_n;

        for (i = 0; i < (int)sizeof page; i++) page[i] = (uint8_t)(i ^ 0x5a);
        cbw_in_seq++;
        cbw_in_len = 255;
        send_in(1, 0x4000, page, sizeof page);
        assert(ep_write_n == base + 1 && ep_write_lens[base] == 252);
        assert(!memcmp(ep_write_data, page, 252));
        assert((rd(DIEPINT(1)) & XFERCOMP) && !(rd(DIEPCTL(1)) & EPENA));
        wr(DIEPINT(1), 0xffu);
        ops->ep_done(1, 1, NULL, 252);
        send_in(1, 0x4000, csw, sizeof csw);
        assert(ep_write_n == base + 2 && ep_write_len == 13);
        assert(!memcmp(ep_write_data, csw, 13));
        wr(DIEPINT(1), 0xffu);
        ops->ep_done(1, 1, NULL, 13);
    }
    printf("bulk IN: a short answer and its status block stay separate\n");

    /* A bulk stall reaches the bridge with its direction. */
    wr(DIEPCTL(1), STALL | 64u);
    assert(ep_stall_n == 1 && ep_stall_ep == 1 && ep_stall_in == 1 && ep_stall_on == 1);
    printf("bulk stall: forwarded\n");

    /* The cable goes: the session ends and the line drops. */
    ops->disconnect();
    assert(ops->connected() == 0 && irq_level == 0);
    assert(!(rd(GOTGCTL) & (1u << 19)));

    printf("test-usb-bridge-dwc2: PASS\n");
    return 0;
}
