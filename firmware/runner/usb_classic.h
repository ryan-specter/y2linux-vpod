/* The USB device function the Classic machine presents to a host: one
 * mass-storage LUN over the volume the ATA model serves. See usb_classic.c for
 * where each identity field comes from in the guest firmware. */
#ifndef USB_CLASSIC_H
#define USB_CLASSIC_H

#include <stdint.h>

/* The product id the guest's own table gives for the Classic (body 0x9680c). */
#define USB_CLASSIC_PID 0x1261u

/* Answer whatever the host has asked since the last call. */
void usb_classic_service(void);

uint16_t usb_classic_vid(void);
uint16_t usb_classic_pid(void);
const char *usb_classic_manufacturer(void);
const char *usb_classic_product(void);
/* The LUN's geometry, in the volume's own logical blocks. */
uint32_t usb_classic_block_bytes(void);
uint32_t usb_classic_blocks(void);
/* 1 after the host ejected the medium via START STOP UNIT (LoEj=1, Start=0),
 * 0 while loaded. */
int usb_classic_ejected(void);

#endif
