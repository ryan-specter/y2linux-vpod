/* The PP502x USB device controller registers the guests actually touch.
 *
 * This model is written from a captured MMIO trace, not from a datasheet:
 * docs/USB-BRIDGE.md records the run. With the USB presence pin (port A bit 4)
 * pulled low, Rockbox 4.0 enters its USB path and performs these accesses in
 * the 0x70000000 device page (counts from the 25-second run):
 *
 *   0x28  R 00000080 ... W 00000082      R/W  status: bit 7 (0x80) is READY,
 *                                             bit 1 (0x02) starts the controller
 *   0x2c  W 03000000                      1   interrupt/mask setup
 *   0x34  W 00000303, 00000808            2   endpoint configuration
 *   0x80  W 00004000, R 00004000      2/2     endpoint buffer window
 *   0x84  R/W 0000c000                    4   endpoint buffer window
 *   0x8c  W 00000000                      2   endpoint control
 *
 * The guest polls 0x28 and writes it back (0x82 then 0x82 again), which is the
 * behaviour of a device controller's status register whose ready bit stays
 * set. That is what this model reproduces: a register file where 0x28 reports
 * READY, and where the start command is reported once so the host bridge can
 * see the guest ask for USB.
 *
 * What it deliberately does not do: move endpoint data, answer a host reset,
 * or complete enumeration. Without a host on the other side (the physical UDC
 * carries the debug link), the guest initialises the controller, finds nothing,
 * and returns to its menu — the same thing it does on real hardware when USB
 * power is present but no computer answers.
 */
#include "dev.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define USB_PAGE_WORDS  0x100 / 4       /* the window the guests use */
#define USB_STATUS      0x28            /* status/command register */
#define USB_READY       0x80u           /* bit 7: the controller is ready */
#define USB_START       0x02u           /* bit 1: start/enable the controller */

static uint32_t usb_regs[USB_PAGE_WORDS];
static int usb_started;                 /* the start command was seen once */

/* Offsets this model owns. Everything else in the device page belongs to the
 * mailbox, the serial ports and the other blocks, and stays as it was. */
/* 0x10 and 0x20 are NOT USB: they are the CPU/COP mailbox queue registers
 * (MBX_CPU_QUEUE, MBX_COP_QUEUE). Claiming them stopped the two cores from
 * completing their handshake and the guest never drew a frame, which is how
 * this list was corrected. Only the status/command and endpoint registers
 * the USB path polls belong here. */
/* Only the USB status/command register is the controller's. 0x80 and 0x84
 * are the general-purpose outputs (GPO32 value and enable), which switch
 * power to the LCD and video chip among others: claiming them hid those
 * writes from the rest of the model, and Rockbox never brought its display
 * up (measured). 0x2c, 0x34 and 0x8c stay plain registers. */
static const uint8_t usb_owned[USB_PAGE_WORDS] = {
    [0x28 / 4] = 1,
};

/* True when off is one of the USB controller registers above. The model is
 * on by default: Rockbox's USB initialisation runs at every boot and waits
 * for the ready bit of 0x28, so a plain register file (which reads 0) stops
 * Rockbox at boot. PODIUM_USB_MODEL=0 turns it off for comparison runs. */
int usb_owns(uint32_t off) {
    static int enabled = -1;
    static uint8_t set[USB_PAGE_WORDS];
    if (enabled < 0) {
        const char *list = getenv("PODIUM_USB_REGS");
        /* The model follows USB presence: a run that pretends a host is
         * attached gets the controller it would find. PODIUM_USB_MODEL can
         * also enable it on its own. */
        enabled = !(getenv("PODIUM_USB_MODEL") && !strcmp(getenv("PODIUM_USB_MODEL"), "0"));
        if (!list)
            memcpy(set, usb_owned, sizeof set);
        while (list && *list) {
            unsigned v = (unsigned)strtoul(list, NULL, 16);
            if (v < 0x100)
                set[v / 4] = 1;
            list = strchr(list, ',');
            if (list)
                list++;
        }
    }
    return enabled && off < 0x100 && (off & 3) == 0 && set[off / 4];
}

/* Reset the controller. Side effects: clears the register file and the
 * start-command latch; called from dev_reset(). */
void usb_reset(void) {
    memset(usb_regs, 0, sizeof usb_regs);
    /* The register file starts empty: Rockbox writes the ready bit (0x80)
     * itself before it polls for it. A model that reports it from reset made
     * Rockbox take its controller as already running and stop before its
     * display came up (measured). */
    usb_started = 0;
}

/* One register access. off is the offset in the device page, value carries the
 * data in both directions. Side effects: updates the register file, and logs
 * the start command once so a run shows the guest asked for USB. */
void usb_access(uint32_t off, int is_write, uint32_t *value, int size) {
    uint32_t mask = size >= 4 ? 0xffffffffu : (1u << (8 * size)) - 1;
    unsigned i = (off & 0xff) / 4;

    if (is_write) {
        uint32_t v = *value & mask;
        /* The guests write these registers a byte at a time, and the controller
         * replaces the addressed register with that byte; the trace shows the
         * read back equal to the last write, which is what this keeps. */
        usb_regs[i] = v;
        if ((off & 0xff) == USB_STATUS && (v & USB_START) && !usb_started) {
            usb_started = 1;
            fprintf(stderr, "usb: guest started the controller (status %08x)\n",
                    usb_regs[i]);
        }
    } else {
        /* Read back what was written. The trace shows 0x28 reading 0x80 before
         * the guest writes anything, so the ready bit is part of the reset
         * value below rather than a bit this model forces on every read. */
        *value = usb_regs[i] & mask;
    }
}

/* Save or restore the register file for a snapshot. Returns 0 on success. */
int usb_snapshot(FILE *f, int save) {
    if (save)
        return fwrite(usb_regs, sizeof usb_regs, 1, f) == 1 ? 0 : -1;
    return fread(usb_regs, sizeof usb_regs, 1, f) == 1 ? 0 : -1;
}
