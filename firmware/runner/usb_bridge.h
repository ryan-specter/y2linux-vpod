/* The guest's USB controller on the Y2's real USB port (usb_bridge.c, dev_arc.c). */
#ifndef USB_BRIDGE_H
#define USB_BRIDGE_H
#include <stdint.h>

/* Runner side: call often; delivers the bridge's events to the controller
 * model and starts or stops the bridge when asked (BRIDGE_REQUEST). */
void usb_bridge_poll(void);

/* A line to the bridge log (/data/podium/logs/usb-bridge.log). */
void usb_bridge_log(const char *fmt, ...);

/* 1 while the bridge holds the port: the guest sees a cable (GPIO L4). */
int usb_bridge_vbus(void);

/* From the controller model (the guest acted): */
void usb_bridge_guest_run(int run);                 /* USBCMD.RUN changed */
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len);  /* control IN data stage */
void usb_bridge_ctrl_ack(void);                     /* control request without IN data: done */
void usb_bridge_ctrl_stall(void);                   /* control request refused */
/* Bulk/int IN: takes data. chunks[] holds the byte length of each guest
 * transfer descriptor, so the bridge can end one host transfer at a TD
 * boundary instead of concatenating a data TD and its CSW TD. */
void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                         const uint32_t *chunks, int nchunks);
void usb_bridge_ep_read(int ep, uint32_t max);      /* bulk/int OUT: up to max bytes */
void usb_bridge_ep_stall(int ep, int in, int stalled);          /* EPCTRL halt/clear */
void usb_bridge_flush(uint32_t pipes);              /* the guest cancelled transfers */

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
 * Writes up to max_map entries into map_out and returns the number mapped. */
int usb_bridge_remap_config(uint8_t *cfg, uint32_t cfg_len,
                            const struct usb_bridge_ep_cap *udc, int udc_n,
                            struct usb_bridge_ep_map *map_out, int max_map);

/* The controller model (dev_arc.c), called by usb_bridge_poll: */
void arc_reset_state(void);
void arc_connect(int on);
void arc_reset(void);
void arc_setup(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local);
void arc_ep_done(int ep, int in, const uint8_t *data, uint32_t len);
int arc_connected(void);
int arc_access(uint32_t addr, int is_write, uint32_t *value, int size);

#endif
