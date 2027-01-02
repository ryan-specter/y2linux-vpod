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
RUNNER_BIN ?= vpod-runner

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
	pv.c rb_root.c s5l8702.c alac.c uartc.c usb_bridge.c usb_bridge_dwc2.c \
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

CALENDAR_SRC := $(wildcard $(ROOT)/firmware/poc/vpod-calendar.c)
ifneq (,$(CALENDAR_SRC))
CALENDAR_CFLAGS := -I$(ROOT)/firmware/poc
else
# A sparse platform worktree has no firmware/poc: the host still builds and
# the Quick Menu's CALENDAR row says the helper is not in this build.
CALENDAR_CFLAGS := -DVPOD_NO_CALENDAR
endif
PLAY_RVX_SRC := $(ROOT)/repriseOS-extensions/extensions/play-launcher/build/play-launcher.rvx
ifneq (,$(wildcard $(PLAY_RVX_SRC)))
all: play-launcher.rvx
play-launcher.rvx: $(PLAY_RVX_SRC)
	cp $< $@
endif

vpod-host: vpod-host.c stb_image.h $(CALENDAR_SRC)
	$(CC) $(CFLAGS) $(CALENDAR_CFLAGS) vpod-host.c $(CALENDAR_SRC) $(LDFLAGS) -o $@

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
	sh test-wave1.sh
	VPOD_INSTALL_CTL=$(CURDIR)/vpod-install-ctl sh $(ROOT)/tools/test-install-progress.sh
	VPOD_STORE_BUILD=1 ./vpod-host --self-test

clean:
	rm -f vpod-host $(RUNNER_BIN) podium-library play-launcher.rvx
	rm -rf .stage

# Stage a self-contained Linux package. Direct/Sideload builds carry the
# guest firmware body and bundled extensions so a fresh install runs offline;
# Store builds carry the same firmware payload set (the bundle policy requires
# it of every variant), add the store-copy.json listing copy and ship no
# click-wheel catalog or game archives: games install from a file.
STAGE_DIR ?= .stage
PAYLOAD_ROOT ?= $(ROOT)
CHECK_BUNDLE ?= $(ROOT)/tools/check-bundle.py
BUNDLE_POLICY ?= $(ROOT)/tools/bundle-policy.json
# The store class is only applied where the policy defines a Linux store
# variant; until the bundling owner adds one, a store stage is checked against
# the direct class and the build says so.
BUNDLE_VARIANT = $(shell python3 -c "import json;v=json.load(open('$(BUNDLE_POLICY)'))['targets']['linux']['variants'];print('store' if '$(STORE_BUILD)'=='1' and 'store' in v else 'direct')" 2>/dev/null || echo direct)

stage: vpod-host $(RUNNER_BIN)
	rm -rf "$(STAGE_DIR)"
	mkdir -p "$(STAGE_DIR)/usr/bin" "$(STAGE_DIR)/usr/lib/vpod" "$(STAGE_DIR)/usr/share/vpod/extensions"
	cp vpod-host "$(STAGE_DIR)/usr/bin/vpod-host"
	cp $(RUNNER_BIN) "$(STAGE_DIR)/usr/lib/vpod/runner"
	[ ! -f podium-library ] || cp podium-library "$(STAGE_DIR)/usr/lib/vpod/"
	cp vpod-install-ctl excluded-extensions.txt "$(STAGE_DIR)/usr/lib/vpod/"
	cp $(PAYLOAD_ROOT)/firmware/poc/Preferences.seed "$(STAGE_DIR)/usr/share/vpod/" 2>/dev/null || true
	[ ! -f play-launcher.rvx ] || cp play-launcher.rvx "$(STAGE_DIR)/usr/share/vpod/"
	for f in reprise.bin osos.bin; do \
		[ ! -f $(PAYLOAD_ROOT)/firmware/guest/classic-2.0.5/$$f ] || \
			cp $(PAYLOAD_ROOT)/firmware/guest/classic-2.0.5/$$f "$(STAGE_DIR)/usr/share/vpod/"; \
	done
	[ ! -f $(PAYLOAD_ROOT)/firmware/.cache/rockbox/rockbox.bin ] || \
		cp $(PAYLOAD_ROOT)/firmware/.cache/rockbox/rockbox.bin "$(STAGE_DIR)/usr/share/vpod/rockbox.bin"
	[ ! -f $(PAYLOAD_ROOT)/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin ] || \
		cp $(PAYLOAD_ROOT)/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin "$(STAGE_DIR)/usr/share/vpod/rockpod.bin"
	if [ -f $(PAYLOAD_ROOT)/firmware/.cache/rockbox/forks/podbox-6g/rockbox.bin ]; then \
		cp $(PAYLOAD_ROOT)/firmware/.cache/rockbox/forks/podbox-6g/rockbox.bin "$(STAGE_DIR)/usr/share/vpod/podbox.bin"; \
	elif [ -f $(PAYLOAD_ROOT)/firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip ]; then \
		unzip -p $(PAYLOAD_ROOT)/firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip '*.bin' > "$(STAGE_DIR)/usr/share/vpod/podbox.bin" 2>/dev/null || rm -f "$(STAGE_DIR)/usr/share/vpod/podbox.bin"; \
	fi
	[ ! -f $(PAYLOAD_ROOT)/firmware/.cache/classic/qemu/Firmware-38.9.0.5 ] || \
		cp $(PAYLOAD_ROOT)/firmware/.cache/classic/qemu/Firmware-38.9.0.5 "$(STAGE_DIR)/usr/share/vpod/Firmware-38.9.0.5"
	if [ -d $(PAYLOAD_ROOT)/firmware/guest/classic-2.0.5/extensions ]; then \
		for rvx in $(PAYLOAD_ROOT)/firmware/guest/classic-2.0.5/extensions/*.rvx; do \
			[ -f "$$rvx" ] || continue; \
			stem=$$(basename "$$rvx" .rvx); \
			grep -qx "$$stem" excluded-extensions.txt || cp "$$rvx" "$(STAGE_DIR)/usr/share/vpod/extensions/"; \
		done; \
	fi
	if [ -x "$(PAYLOAD_ROOT)/tools/games-preinstall" ]; then \
		"$(PAYLOAD_ROOT)/tools/games-preinstall" --variant $$( [ "$(STORE_BUILD)" = "1" ] && echo store || echo direct ) \
			--out "$(STAGE_DIR)/usr/share/vpod/games-reprise" >/dev/null || exit 1; \
	fi
	if [ "$(STORE_BUILD)" = "1" ]; then \
		[ ! -f $(PAYLOAD_ROOT)/tools/store-copy.json ] || \
			cp $(PAYLOAD_ROOT)/tools/store-copy.json "$(STAGE_DIR)/usr/share/vpod/store-copy.json"; \
	else \
		[ ! -f $(PAYLOAD_ROOT)/firmware/poc/games/catalog-clickwheel.tsv ] || \
			cp $(PAYLOAD_ROOT)/firmware/poc/games/catalog-clickwheel.tsv "$(STAGE_DIR)/usr/share/vpod/"; \
	fi
	@$(MAKE) --no-print-directory bundle-check STAGE_DIR="$(STAGE_DIR)"
	@echo "staged $(STAGE_DIR)"

# The bundle policy check: the artifact must match tools/bundle-policy.json for
# its target and variant (tools/check-bundle.py, bundling owner VPOD-96).
.PHONY: bundle-check
bundle-check:
	@if [ "$(BUNDLE_CHECK)" = "0" ]; then echo "bundle-check skipped (BUNDLE_CHECK=0)"; exit 0; fi; \
	if [ ! -f "$(CHECK_BUNDLE)" ] || [ ! -f "$(BUNDLE_POLICY)" ]; then \
		echo "bundle-check: tools/check-bundle.py and tools/bundle-policy.json are needed here but not in this checkout (bundling owner VPOD-96)"; \
		exit 1; \
	fi; \
	if [ "$(STORE_BUILD)" = "1" ] && [ "$(BUNDLE_VARIANT)" = "direct" ]; then \
		echo "bundle-check: bundle-policy.json has no linux store variant yet (bundling owner VPOD-96); the store artifact is checked for store copy and no catalog here"; \
		[ -f "$(STAGE_DIR)/usr/share/vpod/store-copy.json" ] || { echo "bundle-check: store stage has no store-copy.json"; exit 1; }; \
		! find "$(STAGE_DIR)" -name 'catalog-clickwheel.tsv' -o -name '*.ipg' | grep -q . || { echo "bundle-check: store stage ships a click-wheel catalog or game archive"; exit 1; }; \
		exit 0; \
	fi; \
	python3 "$(CHECK_BUNDLE)" --target linux --variant $(BUNDLE_VARIANT) --path "$(STAGE_DIR)" --policy "$(BUNDLE_POLICY)"
