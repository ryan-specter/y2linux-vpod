/*
 * firmware/devices/device.h -- multi-device hardware profile selector.
 *
 * To add a new target device:
 *   1. Create firmware/devices/<id>/device.h defining its IR_DEV_* properties.
 *   2. Create firmware/devices/<id>/build.env defining its toolchain/feature flags.
 *   3. Build with: tools/build-poc.sh --device <id>
 *
 * When compiled without -DIRIDIUM_DEVICE_HEADER=..., defaults to the
 * Innioasis Y2 profile so all existing commands and host tests keep working.
 */
#ifndef IRIDIUM_DEVICE_H
#define IRIDIUM_DEVICE_H

#include <linux/input.h>

#ifdef IRIDIUM_DEVICE_HEADER
#include IRIDIUM_DEVICE_HEADER
#else
#include "y2/device.h"
#endif

/* ---- Sensible defaults for optional device properties ---- */

#ifndef IR_DEV_ID
#define IR_DEV_ID "y2"
#endif
#ifndef IR_DEV_NAME
#define IR_DEV_NAME "Innioasis Y2"
#endif
#ifndef IR_DEV_SHORT_NAME
#define IR_DEV_SHORT_NAME "Y2"
#endif
#ifndef IR_DEV_OS_NAME
#define IR_DEV_OS_NAME "Y2Linux"
#endif
#ifndef IR_DEV_HOST_APP_NAME
#define IR_DEV_HOST_APP_NAME "Reborn"
#endif
#ifndef IR_DEV_HOST_APP_DESC
#define IR_DEV_HOST_APP_DESC "Music player"
#endif
#ifndef IR_DEV_VPOD_FOLDER
#define IR_DEV_VPOD_FOLDER "/data/podium/disk"
#endif
#ifndef IR_DEV_FOLDER_DISK_ONLY
#define IR_DEV_FOLDER_DISK_ONLY 0
#endif
#ifndef IR_DEV_PANEL_PATH
#define IR_DEV_PANEL_PATH "/dev/fb0"
#endif
#ifndef IR_DEV_PANEL_WIDTH
#define IR_DEV_PANEL_WIDTH 480
#endif
#ifndef IR_DEV_PANEL_HEIGHT
#define IR_DEV_PANEL_HEIGHT 360
#endif
#ifndef IR_DEV_BACKLIGHT_PATH
#define IR_DEV_BACKLIGHT_PATH "/sys/class/backlight/y2-backlight/brightness"
#endif
#ifndef IR_DEV_BACKLIGHT_MAX
#define IR_DEV_BACKLIGHT_MAX 32u
#endif
#ifndef IR_DEV_BATTERY_DIR
#define IR_DEV_BATTERY_DIR "/sys/class/power_supply/BAT0"
#endif
#ifndef IR_DEV_BATTERY_FALLBACK_DIR
#define IR_DEV_BATTERY_FALLBACK_DIR "/sys/class/power_supply/battery"
#endif
#ifndef IR_DEV_POWER_JSON
#define IR_DEV_POWER_JSON "/run/y2/power.json"
#endif
#ifndef IR_DEV_DATA_DIR
#define IR_DEV_DATA_DIR "/data/podium"
#endif
#ifndef IR_DEV_STATE_DIR
#define IR_DEV_STATE_DIR "/data/iridium"
#endif
#ifndef IR_DEV_SD_DIR
#define IR_DEV_SD_DIR "/media/sd"
#endif
#ifndef IR_DEV_RUN_DIR
#define IR_DEV_RUN_DIR "/run/podium"
#endif
#ifndef IR_DEV_RUNNER_NAME
#define IR_DEV_RUNNER_NAME "runner-y2"
#endif
#ifndef IR_DEV_EMULATOR_PATH
#define IR_DEV_EMULATOR_PATH "/usr/bin/podium-emulator"
#endif
#ifndef IR_DEV_RADIO_PATH
#define IR_DEV_RADIO_PATH "/usr/bin/podium-radio"
#endif
#ifndef IR_DEV_RADIO_CTL
#define IR_DEV_RADIO_CTL "/usr/bin/podium-radio-ctl"
#endif
#ifndef IR_DEV_AUDIO_PLAYER
#define IR_DEV_AUDIO_PLAYER "/usr/bin/aplay"
#endif
#ifndef IR_DEV_HEADPHONE_INPUT_NAME
#define IR_DEV_HEADPHONE_INPUT_NAME "Y2Audio Headphone"
#endif

/* Hardware capability flags (1 = present, 0 = absent/emulated) */
#ifndef IR_DEV_HAS_GPU_DRM
#define IR_DEV_HAS_GPU_DRM 1
#endif
#ifndef IR_DEV_HAS_POWER_KEY
#define IR_DEV_HAS_POWER_KEY 1
#endif
#ifndef IR_DEV_HAS_VOLUME_KEYS
#define IR_DEV_HAS_VOLUME_KEYS 1
#endif
#ifndef IR_DEV_HAS_WHEEL_I2C_PAD
#define IR_DEV_HAS_WHEEL_I2C_PAD 1
#endif
#ifndef IR_DEV_HAS_RAW_GADGET
#define IR_DEV_HAS_RAW_GADGET 1
#endif
#ifndef IR_DEV_HAS_ALSA
#define IR_DEV_HAS_ALSA 1
#endif
#ifndef IR_DEV_CLASSIC_RAM_MB
#define IR_DEV_CLASSIC_RAM_MB "96"
#endif

/* Scale a logical guest/UI backlight level (0..32) to this device's hardware
 * brightness range (0..IR_DEV_BACKLIGHT_MAX). 0 always maps to 0; nonzero
 * levels map to at least 1 so the panel never goes dark unexpectedly. */
static __attribute__((unused)) unsigned ir_dev_scale_backlight(unsigned level_0_32)
{
    if (level_0_32 == 0)
        return 0;
    if (level_0_32 > 32u)
        level_0_32 = 32u;
    if (IR_DEV_BACKLIGHT_MAX == 32u)
        return level_0_32;
    unsigned scaled = (level_0_32 * (unsigned)IR_DEV_BACKLIGHT_MAX + 16u) / 32u;
    return scaled ? scaled : 1u;
}

/* Return 1 when evdev key code acts as the center Select button on this device. */
static __attribute__((unused)) int ir_dev_is_select_key(unsigned code)
{
    if (code == KEY_ENTER || code == KEY_KPENTER)
        return 1;
#ifdef KEY_OK
    if (code == KEY_OK)
        return 1;
#endif
#ifdef KEY_SELECT
    if (code == KEY_SELECT)
        return 1;
#endif
#ifdef IR_DEV_EXTRA_SELECT_KEY
    if (code == (unsigned)(IR_DEV_EXTRA_SELECT_KEY))
        return 1;
#endif
    return 0;
}

#endif /* IRIDIUM_DEVICE_H */
