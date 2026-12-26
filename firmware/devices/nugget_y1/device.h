/*
 * Device profile: Innioasis Y1 running Nugget OS (MT6572 / Linux 3.4 + liby1)
 */
#ifndef IRIDIUM_DEVICE_NUGGET_Y1_H
#define IRIDIUM_DEVICE_NUGGET_Y1_H

#define IR_DEV_ID                   "nugget_y1"
#define IR_DEV_NAME                 "Innioasis Y1 (Nugget)"
#define IR_DEV_SHORT_NAME           "Y1"
#define IR_DEV_OS_NAME              "Nugget"
#define IR_DEV_HOST_APP_NAME        "Open Nugget"
#define IR_DEV_HOST_APP_DESC        "Return to Nugget OS"
#define IR_DEV_VPOD_FOLDER          "/mnt/sdcard/vPod Disk"
#define IR_DEV_FOLDER_DISK_ONLY     1
#define IR_DEV_PANEL_PATH           "/dev/fb0"
#define IR_DEV_PANEL_WIDTH          480
#define IR_DEV_PANEL_HEIGHT         360
#define IR_DEV_BACKLIGHT_PATH       "/sys/class/leds/lcd-backlight/brightness"
#define IR_DEV_BACKLIGHT_MAX        255u
#define IR_DEV_BATTERY_DIR          "/sys/class/power_supply/battery"
#define IR_DEV_BATTERY_FALLBACK_DIR "/sys/class/power_supply/BAT0"
#define IR_DEV_POWER_JSON           ""
#define IR_DEV_DATA_DIR             "/mnt/sdcard/.vpod"
#define IR_DEV_STATE_DIR            "/mnt/sdcard/.vpod/state"
#define IR_DEV_SD_DIR               "/mnt/sdcard"
#define IR_DEV_RUN_DIR              "/tmp/vpod"
#define IR_DEV_RUNNER_NAME          "runner-nugget_y1"
#define IR_DEV_EMULATOR_PATH        "/mnt/sdcard/.vpod/bin/podium-emulator"
#define IR_DEV_RADIO_PATH           "/mnt/sdcard/.vpod/bin/podium-radio"
#define IR_DEV_RADIO_CTL            "/mnt/sdcard/.vpod/bin/podium-radio-ctl"
#define IR_DEV_AUDIO_PLAYER         "/mnt/sdcard/.vpod/bin/y1-pcm-sink"
#define IR_DEV_HEADPHONE_INPUT_NAME "ACCDET"

/* MT6572 hardware matrix keypad emits keycode 232 for the center Select button */
#define IR_DEV_EXTRA_SELECT_KEY     232u

#define IR_DEV_HAS_GPU_DRM          0
#define IR_DEV_HAS_POWER_KEY        0
#define IR_DEV_HAS_VOLUME_KEYS      0
#define IR_DEV_HAS_WHEEL_I2C_PAD    0
#define IR_DEV_HAS_RAW_GADGET       1
#define IR_DEV_HAS_ALSA             0
#define IR_DEV_CLASSIC_RAM_MB       "96"

#endif /* IRIDIUM_DEVICE_NUGGET_Y1_H */
