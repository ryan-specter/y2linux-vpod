/*
 * Device profile: Innioasis Y1 running Nugget OS (MT6572 / Nugget Linux 6.18.56 + InniLib 2.0)
 *
 * Key hardware facts vs Y2:
 *   - No dedicated Power or Volume buttons: Center Select (MT6323 PWRKEY ->
 *     y1-pmic-keys KEY_ENTER) is the sole hardware wake button.
 *   - Native ARMv7 Generic Timer (CNTVCT) via y1_local_timer (no /proc/y1_cntvct hack).
 *   - Native ALSA PCM (/dev/snd/pcmC0D0p) + Bluetooth A2DP + FM via InniLib 2.0 (inni-pcm-sink).
 *   - Simplefb /dev/fb0 (480x360), /sys/class/backlight/y1-backlight (0..255),
 *     regulator-haptic (FF_RUMBLE), /proc/y1_wheel_pads (8-pad smooth wheel),
 *     ConfigFS + Raw Gadget on musb-hdrc.1.auto.
 */
#ifndef IRIDIUM_DEVICE_Y1_NUGGET_H
#define IRIDIUM_DEVICE_Y1_NUGGET_H

#define IR_DEV_ID                   "y1_nugget"
#define IR_DEV_NAME                 "Innioasis Y1 (Nugget 6.18)"
#define IR_DEV_SHORT_NAME           "Y1"
#define IR_DEV_OS_NAME              "Nugget"
#define IR_DEV_HOST_APP_NAME        "Open Nugget"
#define IR_DEV_HOST_APP_DESC        "Return to Nugget OS"
#define IR_DEV_VPOD_FOLDER          "/mnt/sdcard/vPod Disk"
#define IR_DEV_FOLDER_DISK_ONLY     1

#define IR_DEV_PANEL_PATH           "/dev/fb0"
#define IR_DEV_PANEL_WIDTH          480
#define IR_DEV_PANEL_HEIGHT         360
#define IR_DEV_BACKLIGHT_PATH       "/sys/class/backlight/y1-backlight/brightness"
#define IR_DEV_BACKLIGHT_MAX        255u

#define IR_DEV_BATTERY_DIR          "/sys/class/power_supply/battery"
#define IR_DEV_BATTERY_FALLBACK_DIR "/sys/class/power_supply/BAT0"
#define IR_DEV_USB_SUPPLY_DIR       "/sys/class/power_supply/usb"
#define IR_DEV_UDC_NAME             "musb-hdrc.1.auto"

#define IR_DEV_DATA_DIR             "/mnt/sdcard/.vpod"
#define IR_DEV_STATE_DIR            "/mnt/sdcard/.vpod/state"
#define IR_DEV_SD_DIR               "/mnt/sdcard"
#define IR_DEV_RUN_DIR              "/tmp/vpod"

#define IR_DEV_RUNNER_NAME          "runner-y1"
#define IR_DEV_AUDIO_PLAYER         "/mnt/sdcard/.vpod/bin/inni-pcm-sink"
#define IR_DEV_HEADPHONE_INPUT_NAME "ACCDET"
#define IR_DEV_WHEEL_PADS_PROC      "/proc/y1_wheel_pads"

#define IR_DEV_HAS_GPU_DRM          0
#define IR_DEV_HAS_POWER_KEY        0
#define IR_DEV_HAS_VOLUME_KEYS      0
#define IR_DEV_HAS_WHEEL_I2C_PAD    0
#define IR_DEV_HAS_RAW_GADGET       1
#define IR_DEV_HAS_ALSA             1
#define IR_DEV_CLASSIC_RAM_MB       "96"

#endif /* IRIDIUM_DEVICE_Y1_NUGGET_H */
