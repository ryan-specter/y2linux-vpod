/*
 * Device profile: Innioasis Y2 (MT6582 / Y2Linux 6.18 + Iridium)
 */
#ifndef IRIDIUM_DEVICE_Y2_H
#define IRIDIUM_DEVICE_Y2_H

#define IR_DEV_ID                   "y2"
#define IR_DEV_NAME                 "Innioasis Y2"
#define IR_DEV_SHORT_NAME           "Y2"
#define IR_DEV_OS_NAME              "Iridium"
#define IR_DEV_HOST_APP_NAME        "Reborn"
#define IR_DEV_HOST_APP_DESC        "Return to Reborn"
#define IR_DEV_VPOD_FOLDER          ""
#define IR_DEV_FOLDER_DISK_ONLY     0

#define IR_DEV_PANEL_PATH           "/dev/fb0"
#define IR_DEV_PANEL_WIDTH          480
#define IR_DEV_PANEL_HEIGHT         360
#define IR_DEV_BACKLIGHT_PATH       "/sys/class/backlight/y2-backlight/brightness"
#define IR_DEV_BACKLIGHT_MAX        32u

#define IR_DEV_BATTERY_DIR          "/sys/class/power_supply/BAT0"
#define IR_DEV_BATTERY_FALLBACK_DIR "/sys/class/power_supply/battery"
#define IR_DEV_USB_SUPPLY_DIR       "/sys/class/power_supply/y2-usb-presence"
#define IR_DEV_UDC_NAME             "musb-hdrc.0.auto"

#define IR_DEV_DATA_DIR             "/data/podium"
#define IR_DEV_STATE_DIR            "/data/iridium"
#define IR_DEV_SD_DIR               "/media/sd"
#define IR_DEV_RUN_DIR              "/run/podium"

#define IR_DEV_RUNNER_NAME          "runner-y2"
#define IR_DEV_AUDIO_PLAYER         "/usr/bin/aplay"
#define IR_DEV_HEADPHONE_INPUT_NAME "ACCDET"
#define IR_DEV_WHEEL_PADS_PROC      ""

#define IR_DEV_HAS_GPU_DRM          1
#define IR_DEV_HAS_POWER_KEY        1
#define IR_DEV_HAS_VOLUME_KEYS      1
#define IR_DEV_HAS_WHEEL_I2C_PAD    1
#define IR_DEV_HAS_RAW_GADGET       1
#define IR_DEV_HAS_ALSA             1
#define IR_DEV_CLASSIC_RAM_MB       "128"

#endif /* IRIDIUM_DEVICE_Y2_H */
