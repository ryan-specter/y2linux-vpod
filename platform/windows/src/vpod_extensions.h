/* Portable host extension bridge and hardware capability flags for vPod.
 * Keeps absent hardware (FM radio, BT, Wi-Fi, raw USB gadget) inactive instead
 * of branching on OS name, matching docs/PLATFORMS.md. */
#ifndef VPOD_EXTENSIONS_H
#define VPOD_EXTENSIONS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum VpodCapFlags {
    VPOD_CAP_DISPLAY     = 1u << 0,
    VPOD_CAP_TOUCH_WHEEL = 1u << 1,
    VPOD_CAP_KEYBOARD    = 1u << 2,
    VPOD_CAP_AUDIO_OUT   = 1u << 3,
    VPOD_CAP_MIC         = 1u << 4,
    VPOD_CAP_STORAGE     = 1u << 5,
    VPOD_CAP_USB_ROLE    = 1u << 6,
    VPOD_CAP_CHARGING    = 1u << 7,
    VPOD_CAP_FM_RADIO    = 1u << 8,
    VPOD_CAP_BLUETOOTH   = 1u << 9,
    VPOD_CAP_WIFI        = 1u << 10
};

typedef struct {
    uint32_t caps;
    const char *youtube_ctl;
    const char *catalog_tool;
} VpodExtBridge;

void vpod_ext_init(VpodExtBridge *b, uint32_t caps);
int  vpod_ext_has(const VpodExtBridge *b, uint32_t cap);
int  vpod_ext_youtube_cmd(const VpodExtBridge *b, const char *verb, const char *arg,
                          char *out_buf, size_t out_cap);
int  vpod_ext_catalog_cmd(const VpodExtBridge *b, const char *verb, const char *arg,
                          char *out_buf, size_t out_cap);
int  vpod_ext_catalog_cmd2(const VpodExtBridge *b, const char *verb, const char *arg1,
                           const char *arg2, char *out_buf, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_EXTENSIONS_H */
