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
void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len);  /* bulk IN; takes data */
void usb_bridge_ep_read(int ep, uint32_t max);      /* bulk OUT: up to max bytes */
void usb_bridge_flush(uint32_t pipes);              /* the guest cancelled transfers */

/* The controller model (dev_arc.c), called by usb_bridge_poll: */
void arc_connect(int on);
void arc_reset(void);
void arc_setup(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local);
void arc_ep_done(int ep, int in, const uint8_t *data, uint32_t len);
int arc_connected(void);
int arc_access(uint32_t addr, int is_write, uint32_t *value, int size);

#endif
