# SPDX-License-Identifier: GPL-2.0-or-later
#
# Build native Rockbox 4.0 (ipod6g) plugins for Wi-Fi, Bluetooth,
# YouTube Music and Get Themes, and run host unit tests.
#
# Targets:
#   make            Build build/wi-fi.rock, build/bluetooth.rock,
#                   build/youtube_music.rock, build/themes.rock (needs an ARM compiler;
#                   override ARM_CC / ARM_OBJCOPY if not arm-linux-gnueabihf-*)
#   make test       Compile and run host unit tests (uses native HOST_CC)
#   make verify     Check built .rock headers match Rockbox 4.0 ipod6g ABI
#   make clean      Remove build/

ARM_PREFIX  ?= arm-linux-gnueabihf-
ARM_CC      ?= $(ARM_PREFIX)gcc
ARM_OBJCOPY ?= $(ARM_PREFIX)objcopy
ARM_NM      ?= $(ARM_PREFIX)nm
HOST_CC     ?= cc

OUT         := build

# Freestanding ARMv5TE soft-float flags matching Rockbox 4.0 ipod6g (ARM926EJ-S).
# -marm ensures hypercall UDF 0xe7f600f5 is always a 32-bit ARM instruction.
# Better Keyboard's character sets are the RepriseOS extension's own sets.c,
# compiled in unchanged (never copied). Its shared header comes first so
# sets.h's #include "better_keyboard.h" finds the shared one, not this folder's.
KEYBOARD_DIR    := ../../repriseOS-extensions/extensions/better-keyboard
KEYBOARD_SHARED := ../../repriseOS-extensions/extensions/shared
KEYBOARD_SRCS   := $(KEYBOARD_DIR)/sets.c
KEYBOARD_INC    := -I$(KEYBOARD_SHARED) -I$(KEYBOARD_DIR)

ARM_CFLAGS  := -mcpu=arm926ej-s -marm -mfloat-abi=soft \
               -ffreestanding -nostdlib -fno-pic -fno-pie -fno-builtin \
               -ffunction-sections -fdata-sections -fomit-frame-pointer \
               -std=c11 -Os -Wall -Wextra -Werror $(KEYBOARD_INC)
ARM_LDFLAGS := -T rb_plugin.lds -nostdlib -Wl,--gc-sections -Wl,--build-id=none -Wl,--no-warn-rwx-segments

HOST_CFLAGS := -std=c11 -O2 -Wall -Wextra -Werror -DRB_HOST_TEST $(KEYBOARD_INC) -I.

COMMON_ARM  := rb_crt0.c rb_radio.c

ROCKS       := $(OUT)/wi-fi.rock $(OUT)/bluetooth.rock $(OUT)/youtube_music.rock $(OUT)/themes.rock $(OUT)/credits.rock $(OUT)/power_off.rock $(OUT)/report_bug.rock $(OUT)/better_keyboard.rock $(OUT)/fm_radio.rock $(OUT)/usb_connect.rock
TESTS       := $(OUT)/test_radio $(OUT)/test_wifi $(OUT)/test_bluetooth $(OUT)/test_youtube_music $(OUT)/test_themes $(OUT)/test_power_off $(OUT)/test_report_bug $(OUT)/test_better_keyboard $(OUT)/test_fm_radio $(OUT)/test_usb_connect

.PHONY: all rocks test verify clean

all: rocks

rocks: $(ROCKS)

$(OUT):
	mkdir -p $(OUT)

$(OUT)/better_keyboard_lib.o: better_keyboard.c better_keyboard.h $(KEYBOARD_SRCS) \
		$(KEYBOARD_DIR)/sets.h $(KEYBOARD_SHARED)/better_keyboard.h rb_api.h | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) -DRB_BETTER_KEYBOARD_LIBRARY -c better_keyboard.c -o $@

$(OUT)/wi-fi.elf: $(COMMON_ARM) wifi_model.c wifi.c $(OUT)/better_keyboard_lib.o $(KEYBOARD_SRCS) \
		rb_api.h rb_radio.h wifi_model.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) wifi_model.c wifi.c $(OUT)/better_keyboard_lib.o $(KEYBOARD_SRCS) -o $@

$(OUT)/bluetooth.elf: $(COMMON_ARM) bt_model.c bluetooth.c rb_api.h rb_radio.h bt_model.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) bt_model.c bluetooth.c -o $@

$(OUT)/youtube_music.elf: $(COMMON_ARM) ytm_model.c youtube_music.c $(OUT)/better_keyboard_lib.o $(KEYBOARD_SRCS) \
		rb_api.h rb_radio.h ytm_model.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) ytm_model.c youtube_music.c $(OUT)/better_keyboard_lib.o $(KEYBOARD_SRCS) -o $@

$(OUT)/themes.elf: $(COMMON_ARM) themes_model.c themes.c rb_api.h rb_radio.h themes_model.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) themes_model.c themes.c -o $@

$(OUT)/credits.elf: $(COMMON_ARM) credits.c credits_data.h rb_api.h rb_radio.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) credits.c -o $@

$(OUT)/power_off.elf: $(COMMON_ARM) power_off.c rb_api.h rb_radio.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) power_off.c -o $@

$(OUT)/report_bug.elf: $(COMMON_ARM) report_bug.c report_bug_qr.h rb_api.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) report_bug.c -o $@

$(OUT)/better_keyboard.elf: $(COMMON_ARM) better_keyboard.c better_keyboard.h $(KEYBOARD_SRCS) \
		$(KEYBOARD_DIR)/sets.h $(KEYBOARD_SHARED)/better_keyboard.h rb_api.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) better_keyboard.c $(KEYBOARD_SRCS) -o $@

$(OUT)/fm_radio.elf: $(COMMON_ARM) fm_radio.c rb_api.h rb_radio.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) fm_radio.c -o $@

$(OUT)/usb_connect.elf: $(COMMON_ARM) usb_model.c usb_connect.c rb_api.h rb_radio.h usb_model.h rb_plugin.lds | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $(COMMON_ARM) usb_model.c usb_connect.c -o $@

$(OUT)/%.rock: $(OUT)/%.elf
	$(ARM_OBJCOPY) -O binary $< $@

$(OUT)/test_radio: tests/test_radio.c rb_radio.c rb_radio.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_radio.c rb_radio.c -o $@

$(OUT)/test_wifi: tests/test_wifi.c wifi_model.c wifi.c rb_radio.c rb_api.h rb_radio.h wifi_model.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_wifi.c wifi_model.c wifi.c rb_radio.c -o $@

$(OUT)/test_bluetooth: tests/test_bluetooth.c bt_model.c bluetooth.c rb_radio.c rb_api.h rb_radio.h bt_model.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_bluetooth.c bt_model.c bluetooth.c rb_radio.c -o $@

$(OUT)/test_youtube_music: tests/test_youtube_music.c ytm_model.c youtube_music.c rb_radio.c rb_api.h rb_radio.h ytm_model.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_youtube_music.c ytm_model.c youtube_music.c rb_radio.c -o $@

$(OUT)/test_themes: tests/test_themes.c themes_model.c themes.c rb_radio.c rb_api.h rb_radio.h themes_model.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_themes.c themes_model.c themes.c rb_radio.c -o $@

$(OUT)/test_power_off: tests/test_power_off.c rb_radio.c rb_radio.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_power_off.c rb_radio.c -o $@

$(OUT)/test_report_bug: tests/test_report_bug.c report_bug.c report_bug_qr.h rb_api.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_report_bug.c -o $@

$(OUT)/test_better_keyboard: tests/test_better_keyboard.c better_keyboard.c better_keyboard.h $(KEYBOARD_SRCS) \
		$(KEYBOARD_DIR)/sets.h $(KEYBOARD_SHARED)/better_keyboard.h rb_api.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_better_keyboard.c better_keyboard.c $(KEYBOARD_SRCS) -o $@

$(OUT)/test_fm_radio: tests/test_fm_radio.c fm_radio.c rb_radio.c rb_api.h rb_radio.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_fm_radio.c fm_radio.c rb_radio.c -o $@

$(OUT)/test_usb_connect: tests/test_usb_connect.c usb_model.c rb_radio.c rb_radio.h usb_model.h | $(OUT)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_usb_connect.c usb_model.c rb_radio.c -o $@

test: $(TESTS)
	@for t in $(TESTS); do echo "=== $$t ==="; "./$$t" || exit 1; done

verify: $(ROCKS)
	python3 -c 'import struct, sys; \
	[print(f, "ok:", len(d), "B, entry", hex(h[4]), "api", hex(h[5]), "end", hex(h[3])) \
	 for f in sys.argv[1:] for d in [open(f,"rb").read()] for h in [struct.unpack("<7I", d[:28])] \
	 if not (h[0]==0x526f634b and h[1]==((273<<16)|71) and h[2]==0x0bdfc000 and h[6]==0x66c and h[3]>h[2] and h[4]>=h[2]+28 and h[4]<h[2]+len(d) and h[5]>=h[2]+28 and h[5]+4<=h[2]+len(d) and (h[3]&7)==0) \
	 and (_ for _ in ()).throw(SystemExit("BAD HEADER: "+f+" "+str([hex(x) for x in h]))) or True]' $(ROCKS)

clean:
	rm -rf $(OUT)
