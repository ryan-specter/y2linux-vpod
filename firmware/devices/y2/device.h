/*
 * Device profile: Innioasis Y2 (MT6582 / Y2Linux 6.18)
 */
#ifndef IRIDIUM_DEVICE_Y2_H
#define IRIDIUM_DEVICE_Y2_H

#define IR_DEV_ID                   "y2"
#define IR_DEV_NAME                 "Innioasis Y2"
#define IR_DEV_SHORT_NAME           "Y2"
#define IR_DEV_OS_NAME              "Y2Linux"
#define IR_DEV_HOST_APP_NAME        "Reborn"
#define IR_DEV_HOST_APP_DESC        "Music player"
#define IR_DEV_VPOD_FOLDER          "/data/podium/disk"
#define IR_DEV_FOLDER_DISK_ONLY     0
#define IR_DEV_PANEL_PATH           "/dev/fb0"
#define IR_DEV_PANEL_WIDTH          480
#define IR_DEV_PANEL_HEIGHT         360
#define IR_DEV_BACKLIGHT_PATH       "/sys/class/backlight/y2-backlight/brightness"
#define IR_DEV_BACKLIGHT_MAX        32u
#define IR_DEV_BATTERY_DIR          "/sys/class/power_supply/BAT0"
#define IR_DEV_BATTERY_FALLBACK_DIR "/sys/class/power_supply/battery"
#define IR_DEV_POWER_JSON           "/run/y2/power.json"
#define IR_DEV_DATA_DIR             "/data/podium"
#define IR_DEV_STATE_DIR            "/data/iridium"
#define IR_DEV_SD_DIR               "/media/sd"
#define IR_DEV_RUN_DIR              "/run/podium"
#define IR_DEV_RUNNER_NAME          "runner-y2"
#define IR_DEV_EMULATOR_PATH        "/usr/bin/podium-emulator"
#define IR_DEV_RADIO_PATH           "/usr/bin/podium-radio"
#define IR_DEV_RADIO_CTL            "/usr/bin/podium-radio-ctl"
#define IR_DEV_AUDIO_PLAYER         "/usr/bin/aplay"
#define IR_DEV_HEADPHONE_INPUT_NAME "Y2Audio Headphone"

#define IR_DEV_HAS_GPU_DRM          1
#define IR_DEV_HAS_POWER_KEY        1
#define IR_DEV_HAS_VOLUME_KEYS      1
#define IR_DEV_HAS_WHEEL_I2C_PAD    1
#define IR_DEV_HAS_RAW_GADGET       1
#define IR_DEV_HAS_ALSA             1

#endif /* IRIDIUM_DEVICE_Y2_H */
