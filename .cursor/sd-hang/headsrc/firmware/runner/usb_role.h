/* Shared USB connector role facts for the guest runtime.
 *
 * The Y2 charger classifies the USB source with BC1.1 and reports it in
 * /sys/class/power_supply/y2-usb-presence/usb_type as the kernel's
 * power_supply format, with the active type bracketed and the supported list
 * after it: "[SDP] SDP DCP CDP BrickID".  SDP or CDP is a data host; DCP or
 * APPLE_BRICK_ID (BrickID) is a charge-only source; UNKNOWN is reported while
 * the source is being detected or when no source is present.  Only a data
 * host may take the port from the simulated iAP accessory.
 */
#ifndef USB_ROLE_H
#define USB_ROLE_H

/* 1 when a usb_type text names a data host (SDP or CDP). */
int usb_role_host_from_type(const char *type);

/* 1 while the kernel reports a data host on the Y2 USB port.
 * PODIUM_POWER_SUPPLY_DIR selects the supply directory (tests).
 * PODIUM_USB_HOST=0|1 overrides the fixture tree for a test. */
int usb_bridge_host_attached(void);

/* The shared start gate for the guest USB bridge: power on the port, a data
 * host classified by BC1.1, and the connector role machine has withdrawn the
 * accessory and left the iAP link quiet.  usb_bridge.c gates bridge_start()
 * and usb_bridge_poll() on this; tests assert it directly. */
int usb_bridge_role_start_allowed(int cable_present, int insert_allowed);

#endif /* USB_ROLE_H */
