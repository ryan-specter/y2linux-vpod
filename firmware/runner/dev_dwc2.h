/* The S5L8702's USB 2.0 OTG controller (DWC2) in device mode, 0x38400000.
 *
 * The guest firmware's USB stack is the device: it writes the core's registers,
 * reads setup packets out of the receive FIFO and pushes its answers into the
 * transmit FIFOs. On the player that stack runs and this file only has to carry
 * its traffic. A host-side test has no guest stack to run, so the same register
 * and FIFO path is also reachable from a virtual host (dwc2_host_*) and from the
 * model's own device function (usb_classic.c), which answers the requests the
 * guest's stack would and yields the controller the moment the guest claims an
 * endpoint -- see dwc2_guest_claimed().
 *
 * Which registers are modelled, and which are not, is stated at each one in
 * dev_dwc2.c. Reset values are the core's own; every register that the guest
 * reads back keeps what it wrote.
 */
#ifndef DEV_DWC2_H
#define DEV_DWC2_H

#include <stdint.h>

#define DWC2_BASE        0x38400000u
#define DWC2_SIZE        0x00040000u
#define DWC2_EP_MAX      8             /* device endpoints the core reports */
#define DWC2_PKT_MAX     512           /* largest packet a bulk endpoint carries */
#define DWC2_CTRL_MPS    64            /* control endpoint packet size */

/* --- the guest's side: MMIO --- */
int  dwc2_mem_read(uint32_t off, uint32_t *out);
int  dwc2_mem_write(uint32_t off, uint32_t val, int size);
void dwc2_reset(void);

/* 1 once the guest's own stack has programmed an endpoint or its address: the
 * controller is then the guest's and the model's device function stays out. */
int  dwc2_guest_claimed(void);

/* The core's internal DMA: the machine supplies guest-memory access, the core
 * moves the bytes in and out of the packet FIFOs with it. */
void dwc2_set_dma(void (*fn)(uint32_t addr, uint8_t *buf, uint32_t len,
                             int to_guest));

/* 1 while GINTSTS under GINTMSK is non-zero: the core's interrupt line. */
uint32_t dwc2_irq_pending(void);
/* 1 once the guest's stack has connected the device and armed its control
 * endpoint: what a host on the port can see. */
int  dwc2_device_attached(void);
/* 1 while the guest holds the core in soft disconnect (DCTL bit 1). */
int  dwc2_device_off_bus(void);
/* The device address the guest's stack programmed into DCFG. */
int  dwc2_device_address(void);
/* Where the core's DMA put the last setup packet it delivered. */
uint32_t dwc2_last_setup_dma(void);
/* Setup packets the core delivered into guest memory, and how many of those
 * completions the guest's own handler acknowledged. */
unsigned dwc2_setups_delivered(void);
unsigned dwc2_setups_acked(void);

/* --- the device function's side (usb_classic.c) --- */
/* Hand back the next setup packet the host sent, or 0 when none is waiting. */
int  dwc2_device_take_setup(uint8_t setup[8], uint8_t *ep);
/* Queue a data reply on an IN endpoint; the host drains it. */
void dwc2_device_in(uint8_t ep, const uint8_t *buf, uint32_t len);
/* Take a data packet the host sent to an OUT endpoint; 0 when none is waiting. */
int  dwc2_device_take_out(uint8_t ep, uint8_t *buf, uint32_t cap, uint32_t *len);
/* Complete the status stage of a control transfer (an IN of zero length). */
void dwc2_device_status(void);
/* Refuse the request in flight: the host sees a stalled control endpoint. */
void dwc2_device_stall(void);
/* Bytes still queued on an IN endpoint (0 when the host has taken them). */
unsigned dwc2_device_in_pending(uint8_t ep);

/* --- the host's side (the test's virtual host) --- */
void     dwc2_host_bus_reset(void);
void     dwc2_host_connect(int on);
/* Start the device function once (no-op when the guest has claimed the core). */
void     dwc2_device_service(void);

/* One control transfer. `in`/`out` may be NULL; returns bytes moved in the data
 * stage, or -1 when the device stalled the request or the direction is wrong. */
int dwc2_host_control(uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue,
                      uint16_t wIndex, uint16_t wLength,
                      const uint8_t *out, uint32_t out_len,
                      uint8_t *in, uint32_t in_len);

/* Bulk transfers. `out` returns 0 when the endpoint NAKed, 1 when the packet
 * was accepted; `in` returns bytes read (0 when NAKed). */
int dwc2_host_bulk_out(uint8_t ep, const uint8_t *buf, uint32_t len);
int dwc2_host_bulk_in(uint8_t ep, uint8_t *buf, uint32_t cap, uint32_t *got);
unsigned dwc2_device_out_arms(uint8_t ep);
uint32_t dwc2_device_out_dma(uint8_t ep);

/* Host traffic for a guest-driven device: the packet is queued and the guest's
 * own steps (its interrupt handler, its driver) complete the transfer. */
void     dwc2_host_send_setup(const uint8_t setup[8]);
void     dwc2_host_send_status(void);
void     dwc2_host_send_out(uint8_t ep, const uint8_t *buf, uint32_t len);
unsigned dwc2_host_in_pending(uint8_t ep);
unsigned dwc2_host_in_take(uint8_t ep, uint8_t *buf, uint32_t cap, uint32_t *got);
int      dwc2_host_in_ready(uint8_t ep);

/* --- a real computer on the cable (the runner's USB bridge, usb_bridge_dwc2.c) ---
 *
 * The bridge needs to hear what the guest's driver does at the moment it does
 * it, because a computer is waiting on the other end: */
enum dwc2_guest_event {
    DWC2_EV_RUN,      /* a DCTL write; arg 1 = soft disconnect clear (pull-up on) */
    DWC2_EV_IN_ARM,   /* DIEPCTLn.EPENA written: DIEPTSIZ bytes at DIEPDMA to send */
    DWC2_EV_OUT_ARM,  /* DOEPCTLn.EPENA written: a receive buffer is offered */
    DWC2_EV_STALL,    /* EPCTL.STALL changed; arg bit 1 = IN, bit 0 = stalled */
    DWC2_EV_ACK,      /* the guest cleared core interrupts (GINTSTS write) */
    DWC2_EV_EP0_ACK,  /* the guest cleared endpoint 0's transfer-complete */
};
/* Install the bridge's handler (NULL removes it). It runs inside the guest's
 * register write, after the write took effect. For DWC2_EV_IN_ARM a return of
 * 1 says the bridge owns the transfer, so the model does not also stage it
 * for its own host. Not cleared by dwc2_reset(). */
void dwc2_set_bridge(int (*fn)(int ev, unsigned ep, uint32_t arg));
/* The core's interrupt output: called with the new level after every register
 * write and every bridge event, so the line drops the moment the guest clears
 * the last cause. Not cleared by dwc2_reset(). */
void dwc2_set_irq(void (*fn)(int level));
/* VBUS from a computer: B-session valid (GOTGCTL bit 19), no bus event. */
void dwc2_bridge_vbus(int on);
/* 1 when a SETUP can land in guest memory: internal DMA on, DOEPDMA0 named and
 * no unacknowledged bus reset or enumeration-done interrupt. */
int  dwc2_bridge_setup_ready(void);
/* The IN transfer the guest armed on `ep`: its bytes are copied out of guest
 * memory into a malloc()ed buffer at *out (NULL for zero bytes); returns the
 * length, or -1 when the guest runs the core without internal DMA (its data
 * is then in the FIFO windows, which only the model's own host serves). The
 * endpoint stays armed until dwc2_bridge_in_done(). */
int dwc2_bridge_in_take(unsigned ep, uint8_t **out);
/* The computer took that transfer: DIEPTSIZ to zero, XFERCOMP, EPENA clear. */
void dwc2_bridge_in_done(unsigned ep);
/* Bytes the OUT transfer armed on `ep` still accepts. */
uint32_t dwc2_bridge_out_room(unsigned ep);
/* Put host bytes into the OUT transfer armed on `ep`, after what is already
 * there. `last` = these bytes end the computer's transfer (a short packet).
 * Returns the bytes taken; *done is set when the guest's transfer completed
 * (its buffer is full, or `last` and everything was taken), which raises
 * XFERCOMP. A zero-length `last` put is a status-stage packet. */
uint32_t dwc2_bridge_out_put(unsigned ep, const uint8_t *data, uint32_t len,
                             int last, int *done);
/* The control endpoint's packet size the guest programmed (DIEPCTL0 bits 1:0). */
unsigned dwc2_bridge_ep0_mps(void);

/* 1 when the device has been given a configuration by SET_CONFIGURATION. */
int dwc2_host_configured(void);
/* The device function records the configuration the host selected. */
void dwc2_host_set_configured(int on);
/* 1 when the last control request to this endpoint was stalled. */
int dwc2_host_stalled(uint8_t ep);

#endif
