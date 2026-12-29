/* Host builds without Linux raw-gadget: the guest USB bridge is a no-op.
 *
 * The production player runs usb_bridge.c on Linux, where /dev/raw-gadget
 * hands the real USB device controller to the guest. macOS, iOS and Windows
 * host builds have no raw-gadget device, so the USB bridge exports the same
 * symbols as an idle port. The guest still runs; its USB stack sees no cable
 * unless the caller emulates one. This keeps the machine buildable on every
 * target without firmware branches. */
#include "usb_bridge.h"
#include "usb_role.h"

#include <stddef.h>

void usb_bridge_poll(void) {}
int usb_bridge_pending(void) { return 0; }
int usb_bridge_wake_fd(void) { return -1; }
void usb_bridge_log(const char *fmt, ...) { (void)fmt; }
int usb_bridge_vbus(void) { return 0; }
int usb_bridge_take_touch(void) { return 0; }
int usb_bridge_cable(void) { return 0; }
void usb_bridge_guest_run(int run) { (void)run; }
void usb_bridge_cbw_in_phase(uint32_t *len, uint32_t *seq) {
    if (len) *len = 0;
    if (seq) *seq = 0;
}
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len) { (void)data; (void)len; }
void usb_bridge_ctrl_ack(void) {}
void usb_bridge_ctrl_stall(void) {}
void usb_bridge_ctrl_in_tok(unsigned token, const uint8_t *data, uint32_t len) {
    (void)token; (void)data; (void)len;
}
void usb_bridge_ctrl_ack_tok(unsigned token) { (void)token; }
void usb_bridge_ctrl_stall_tok(unsigned token) { (void)token; }
void usb_bridge_ctrl_abandon(void) {}
void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                         const uint32_t *chunks, int nchunks) {
    (void)ep; (void)data; (void)len; (void)chunks; (void)nchunks;
}
void usb_bridge_ep_read(int ep, uint32_t max) { (void)ep; (void)max; }
void usb_bridge_ep_stall(int ep, int in, int stalled) { (void)ep; (void)in; (void)stalled; }
void usb_bridge_flush(uint32_t pipes) { (void)pipes; }
int usb_bridge_remap_config(uint8_t *cfg, uint32_t cfg_len,
                            const struct usb_bridge_ep_cap *udc, int udc_n,
                            struct usb_bridge_ep_map *map_out, int max_map,
                            int high_speed) {
    (void)cfg; (void)cfg_len; (void)udc; (void)udc_n;
    (void)map_out; (void)max_map; (void)high_speed;
    return 0;
}
void usb_bridge_set_controller(const struct usb_bridge_controller *c) { (void)c; }
