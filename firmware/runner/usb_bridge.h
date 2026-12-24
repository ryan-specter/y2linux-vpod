/* The guest's USB controller on the Y2's real USB port (usb_bridge.c, dev_arc.c). */
#ifndef USB_BRIDGE_H
#define USB_BRIDGE_H
#include <stdint.h>

/* Runner side: call often; delivers the bridge's events to the controller
 * model and starts or stops the bridge when asked (BRIDGE_REQUEST). */
void usb_bridge_poll(void);
/* Nonzero while the bridge has events queued for the guest (one memory
 * load; safe to call on every runner check). */
int usb_bridge_pending(void);
/* An eventfd that becomes readable when the bridge queues an event, so a
 * sleeping guest core can wait on it instead of a fixed timeout; -1 if none. */
int usb_bridge_wake_fd(void);

/* A line to the bridge log (/data/podium/logs/usb-bridge.log). */
void usb_bridge_log(const char *fmt, ...);

/* 1 while the bridge holds the port: the guest sees a cable (GPIO L4). */
int usb_bridge_vbus(void);
int usb_bridge_take_touch(void);    /* 1 once after a computer is connected */

/* 1 while the platform senses USB power on the port (a computer or a
 * charger), 0 when the cable is out (GPIO L5). Live in the kernel, so a
 * guest session that pauses the platform's power daemon cannot leave the
 * guest reading a stale "Charging". */
int usb_bridge_cable(void);

/* 1 when the guest's USBCMD.RUN clear has lasted the eject grace: the port is
 * still powered but the guest let go of the device (an eject), so the bridge
 * stops. Milliseconds, like every time in the bridge — a grace compared in the
 * wrong unit once tore the session down after one poll and the computer saw
 * the disconnect this work exists to prevent. Kept here so a host test can
 * check the contract. */
#define USB_BRIDGE_EJECT_GRACE_MS 2000
static inline int usb_bridge_eject_is_due(long long run_off_ms, long long now_ms) {
    return run_off_ms != 0 && now_ms - run_off_ms >= USB_BRIDGE_EJECT_GRACE_MS;
}

/* From the controller model (the guest acted): */
void usb_bridge_guest_run(int run);                 /* USBCMD.RUN changed */
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len);  /* control IN data stage */
void usb_bridge_ctrl_ack(void);                     /* control request without IN data: done */
void usb_bridge_ctrl_stall(void);                   /* control request refused */
/* Same answers tagged with the token the setup carried. A late answer for an
 * older request is dropped instead of satisfying the host's new request. */
void usb_bridge_ctrl_in_tok(unsigned token, const uint8_t *data, uint32_t len);
void usb_bridge_ctrl_ack_tok(unsigned token);
void usb_bridge_ctrl_stall_tok(unsigned token);
/* The host gave up on the request the guest still holds: let the next setup
 * go instead of waiting forever for a guest that ignores the request. */
void usb_bridge_ctrl_abandon(void);
/* Bulk/int IN: takes data. chunks[] holds the byte length of each guest
 * transfer descriptor, so the bridge can end one host transfer at a TD
 * boundary instead of concatenating a data TD and its CSW TD. */
void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                         const uint32_t *chunks, int nchunks);
void usb_bridge_ep_read(int ep, uint32_t max);      /* bulk/int OUT: up to max bytes */
void usb_bridge_ep_stall(int ep, int in, int stalled);          /* EPCTRL halt/clear */
void usb_bridge_flush(uint32_t pipes);              /* the guest cancelled transfers */
/* The computer's current Bulk-Only data-in phase: its dCBWDataTransferLength
 * (0 when the computer reads no data) and a sequence number that changes with
 * every command block. Used by the Classic's DWC2 adapter to packetize a
 * multi-transfer data stage at the computer's own lengths. */
void usb_bridge_cbw_in_phase(uint32_t *len, uint32_t *seq);

/* Hardware UDC endpoint capability descriptor used for endpoint remapping. */
struct usb_bridge_ep_cap {
    uint8_t addr;           /* hardware endpoint number (1..15) or 0xff (any) */
    uint8_t type_bulk;
    uint8_t type_int;
    uint8_t type_iso;
    uint8_t dir_in;
    uint8_t dir_out;
    uint16_t maxpacket;     /* 0 = unspecified */
};

/* One mapped endpoint between the guest's descriptor and the host UDC. */
struct usb_bridge_ep_map {
    uint8_t guest_addr;     /* guest bEndpointAddress (with 0x80 dir bit) */
    uint8_t host_addr;      /* UDC bEndpointAddress (with 0x80 dir bit) */
    uint8_t attr;           /* bmAttributes */
    uint16_t maxpacket;     /* wMaxPacketSize after UDC limit clamping */
    uint8_t interval;
    uint8_t iface;
    uint8_t altsetting;
};

/* Rewrite active-altsetting endpoint descriptors in a configuration descriptor
 * so every guest endpoint binds to a compatible, unused UDC hardware endpoint.
 * Writes up to max_map entries into map_out and returns the number mapped.
 *
 * An interface that cannot be served completely is removed from the
 * configuration rather than returned with endpoints that will not enable, so
 * the host never sees a function it cannot use. cfg[2..3] (wTotalLength) and
 * cfg[4] (bNumInterfaces) are rewritten to the surviving descriptors: read the
 * length from the header after the call, not from the guest's original. */
int usb_bridge_remap_config(uint8_t *cfg, uint32_t cfg_len,
                            const struct usb_bridge_ep_cap *udc, int udc_n,
                            struct usb_bridge_ep_map *map_out, int max_map,
                            int high_speed);

/* The device controller the bridge hands the computer's traffic to. Every call
 * comes from usb_bridge_poll() on the guest's own thread:
 *   connect(1)  the port is the guest's and a cable powers it (B-session valid);
 *   disconnect  the cable or the bridge went away: end the session;
 *   reset       the computer reset the bus;
 *   setup       a control request (`data`/`len` = an OUT data stage; `local`
 *               = the bridge's own request, whose answer is not forwarded);
 *   ep_done     a bulk/interrupt transfer finished on the computer's side
 *               (IN: `len` bytes sent; OUT: `data`, `len` received);
 *   connected   1 between connect(1) and disconnect().
 * The default is the iPod Video's ARC controller (dev_arc.c); a machine with
 * another core installs its own with usb_bridge_set_controller() before the
 * guest runs. The bridge's answer API above is the same for every core. */
struct usb_bridge_controller {
    void (*connect)(int on);
    void (*disconnect)(void);
    void (*reset)(void);
    /* token identifies this control request in the answers from the core. */
    void (*setup)(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local,
                  unsigned token);
    void (*ep_done)(int ep, int in, const uint8_t *data, uint32_t len);
    int  (*connected)(void);
    /* Runs on the guest thread outside the guest's register writes. */
    void (*service)(void);
    int  (*pending)(void);
    void (*abandon)(void);
};
void usb_bridge_set_controller(const struct usb_bridge_controller *c);

/* The iPod Classic's DWC2 core behind the bridge (usb_bridge_dwc2.c). */
void usb_bridge_dwc2_install(void);

/* The controller model (dev_arc.c), called by usb_bridge_poll: */
void arc_reset_state(void);
void arc_connect(int on);
void arc_reset(void);
void arc_setup(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local,
               unsigned token);
void arc_ep_done(int ep, int in, const uint8_t *data, uint32_t len);
int arc_connected(void);
int arc_access(uint32_t addr, int is_write, uint32_t *value, int size);

#endif
