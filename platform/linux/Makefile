# vPod Linux desktop host and shared Classic runner.
#
#   make               build vpod-host and vpod-runner (with vpu.c)
#   make test          run the host self-test in both themes and store mode
#   make USE_SDL2=1    windowed SDL2 host (libsdl2-dev or Homebrew SDL2)
#   make STORE_BUILD=1 Rockbox UI Simulator store flavour
#
# The runner is the shared firmware/runner from this checkout. On 32-bit ARM
# it links the vendored fixed-point FAAD objects; on other hosts it links the
# system libfaad (-lfaad) when neaacdec.h is installed, which enables AAC.

CC ?= gcc
CFLAGS ?= -O2 -std=gnu99 -Wall -Wextra
LDFLAGS ?= -lm -lpthread

ROOT ?= ../..
RUNNER_DIR := $(ROOT)/firmware/runner
RUNNER_BIN := vpod-runner

SDL2_CFLAGS ?= $(shell sdl2-config --cflags 2>/dev/null || pkg-config --cflags sdl2 2>/dev/null)
SDL2_LIBS   ?= $(shell sdl2-config --libs 2>/dev/null || pkg-config --libs sdl2 2>/dev/null)

ifeq ($(USE_SDL2),1)
CFLAGS  += -DVPOD_USE_SDL2 $(SDL2_CFLAGS)
LDFLAGS += $(SDL2_LIBS)
endif

ifeq ($(STORE_BUILD),1)
CFLAGS  += -DVPOD_STORE_BUILD=1
endif

RUNNER_SRCS := acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c \
	dev_dma.c dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c \
	dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c \
	image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c \
	pv.c rb_root.c s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c \
	usb_classic.c usb_role.c vcpu.c vdisk.c video.c vpu.c
RUNNER_CFLAGS := $(CFLAGS) -D_FILE_OFFSET_BITS=64 -I$(RUNNER_DIR)
RUNNER_LIBS := -lpthread -lm
RUNNER_EXTRA :=

# 32-bit ARM (Alpine armv7, Raspberry Pi OS armhf) defines __arm__, so the
# runner calls the FAAD symbols in firmware/runner/faad/*.o directly. The
# text segment sits above the guest's fixed low mapping windows.
RUNNER_MACHINE := $(shell $(CC) -dumpmachine 2>/dev/null)
ifneq (,$(filter arm-linux-gnueabi% armv7%-linux-gnu% armv7%-linux-musl% armv6%-linux-gnueabi%,$(RUNNER_MACHINE)))
RUNNER_EXTRA := $(wildcard $(RUNNER_DIR)/faad/*.o)
RUNNER_LIBS += -Wl,-Ttext-segment=0x30000000 -Wl,-z,noseparate-code
else
HAVE_HOST_FAAD := $(shell printf '\#include <neaacdec.h>\nint main(void){return 0;}\n' | $(CC) -x c - -lfaad -o /tmp/.vpod-faad-probe >/dev/null 2>&1 && echo 1; rm -f /tmp/.vpod-faad-probe)
ifeq ($(HAVE_HOST_FAAD),1)
RUNNER_CFLAGS += -DVPOD_HOST_FAAD
RUNNER_LIBS += -lfaad
endif
endif

.PHONY: all clean test runner host stage
all: vpod-host $(RUNNER_BIN)
host: vpod-host
runner: $(RUNNER_BIN)

CALENDAR_SRC := $(ROOT)/firmware/poc/vpod-calendar.c
PLAY_RVX_SRC := $(ROOT)/repriseOS-extensions/extensions/play-launcher/build/play-launcher.rvx
ifneq (,$(wildcard $(PLAY_RVX_SRC)))
all: play-launcher.rvx
play-launcher.rvx: $(PLAY_RVX_SRC)
	cp $< $@
endif

vpod-host: vpod-host.c stb_image.h $(CALENDAR_SRC)
	$(CC) $(CFLAGS) -I$(ROOT)/firmware/poc vpod-host.c $(CALENDAR_SRC) $(LDFLAGS) -o $@

$(RUNNER_BIN): $(addprefix $(RUNNER_DIR)/,$(RUNNER_SRCS))
	@test -f $(RUNNER_DIR)/vpu.c || { echo "$(RUNNER_BIN): $(RUNNER_DIR) not found; run from a full repository checkout"; exit 1; }
	$(CC) $(RUNNER_CFLAGS) $(addprefix $(RUNNER_DIR)/,$(RUNNER_SRCS)) $(RUNNER_EXTRA) $(RUNNER_LIBS) -o $@

# The library tool that --sync/--import calls; built when the full checkout
# has firmware/poc (a sparse platform worktree does not).
ifneq (,$(wildcard $(ROOT)/firmware/poc/podium-library.c))
all: podium-library
podium-library: $(ROOT)/firmware/poc/podium-library.c
	$(CC) $(CFLAGS) $< -lm -o $@
endif

test: vpod-host
	./vpod-host --self-test
	VPOD_THEME=light ./vpod-host --self-test
	VPOD_THEME=dark ./vpod-host --self-test
	sh test-get-more.sh
	VPOD_STORE_BUILD=1 ./vpod-host --self-test

clean:
	rm -f vpod-host $(RUNNER_BIN) podium-library play-launcher.rvx
	rm -rf .stage

# Stage a self-contained Linux package. Direct/Sideload builds carry the
# guest firmware body and bundled extensions so a fresh install runs offline;
# Store builds carry only open-source Rockbox and rely on local ZIP imports.
STAGE_DIR ?= .stage
stage: vpod-host $(RUNNER_BIN)
	rm -rf "$(STAGE_DIR)"
	mkdir -p "$(STAGE_DIR)/usr/bin" "$(STAGE_DIR)/usr/lib/vpod" "$(STAGE_DIR)/usr/share/vpod/extensions"
	cp vpod-host "$(STAGE_DIR)/usr/bin/vpod-host"
	cp $(RUNNER_BIN) "$(STAGE_DIR)/usr/lib/vpod/runner"
	[ ! -f podium-library ] || cp podium-library "$(STAGE_DIR)/usr/lib/vpod/"
	cp vpod-install-ctl excluded-extensions.txt "$(STAGE_DIR)/usr/lib/vpod/"
	cp $(ROOT)/firmware/poc/Preferences.seed "$(STAGE_DIR)/usr/share/vpod/" 2>/dev/null || true
	[ ! -f play-launcher.rvx ] || cp play-launcher.rvx "$(STAGE_DIR)/usr/share/vpod/"
	if [ "$(STORE_BUILD)" = "1" ]; then \
		[ ! -f $(ROOT)/firmware/.cache/rockbox/rockbox.bin ] || cp $(ROOT)/firmware/.cache/rockbox/rockbox.bin "$(STAGE_DIR)/usr/share/vpod/rockbox.bin"; \
		[ ! -f $(ROOT)/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin ] || cp $(ROOT)/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin "$(STAGE_DIR)/usr/share/vpod/rockpod.bin"; \
	else \
		for f in reprise.bin osos.bin; do [ ! -f $(ROOT)/firmware/guest/classic-2.0.5/$$f ] || cp $(ROOT)/firmware/guest/classic-2.0.5/$$f "$(STAGE_DIR)/usr/share/vpod/"; done; \
		for f in $(ROOT)/firmware/.cache/rockbox/rockbox.bin $(ROOT)/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin; do [ ! -f $$f ] || cp $$f "$(STAGE_DIR)/usr/share/vpod/"; done; \
		if [ -d $(ROOT)/firmware/guest/classic-2.0.5/extensions ]; then \
			for rvx in $(ROOT)/firmware/guest/classic-2.0.5/extensions/*.rvx; do \
				[ -f "$$rvx" ] || continue; \
				stem=$$(basename "$$rvx" .rvx); \
				grep -qx "$$stem" excluded-extensions.txt || cp "$$rvx" "$(STAGE_DIR)/usr/share/vpod/extensions/"; \
			done; \
		fi; \
	fi
	@echo "staged $(STAGE_DIR)"
