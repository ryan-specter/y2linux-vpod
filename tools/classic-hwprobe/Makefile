# SPDX-License-Identifier: GPL-3.0-only
# Build `hwprobe.rvx` into firmware/.cache/classic/hwprobe.rvx and run host
# protocol unit tests (`make check`).
SDK ?= ../../firmware/.cache/rvx-sdk
TOOLCHAIN ?= ../../firmware/.cache/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-linux-gnueabihf/bin/arm-none-linux-gnueabihf-
OUT ?= ../../firmware/.cache/classic/hwprobe-build
RVX_OUT ?= ../../firmware/.cache/classic/hwprobe.rvx
PYTHON ?= python3 -B
CC ?= cc

ARM_CC := "$(TOOLCHAIN)gcc"
CORE_MANIFEST := $(SDK)/core.toml
SCRIPTS := $(OUT)/exports.ld $(OUT)/imports.ld

ARM_CFLAGS := -mcpu=arm926ej-s -mthumb -mthumb-interwork -mfloat-abi=soft \
    -mlong-calls -Os -std=c11 -ffreestanding -fno-builtin -fno-common \
    -fno-pic -fno-jump-tables -fno-unwind-tables \
    -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
    -Wno-missing-field-initializers -ffunction-sections -fdata-sections \
    -I"$(SDK)" -include "$(OUT)/optional.h"

ARM_LDFLAGS := -nostdlib -Wl,-T,"$(SDK)/rvx.lds" -Wl,--emit-relocs \
    -Wl,--gc-sections -Wl,--just-symbols="$(SDK)/osos-2.0.5.ld" \
    -Wl,-T,"$(OUT)/exports.ld" -Wl,-T,"$(OUT)/imports.ld"

.PHONY: all clean check

all: $(RVX_OUT)

$(OUT):
	mkdir -p "$(OUT)"

$(OUT)/manifest.mk: manifest.toml | $(OUT)
	$(PYTHON) "$(SDK)/manifest.py" makefile $< > "$@"

$(OUT)/optional.h: manifest.toml $(CORE_MANIFEST) | $(OUT)
	$(PYTHON) "$(SDK)/manifest.py" optional $< "$(SDK)/core.toml" > "$@"

$(OUT)/exports.ld: manifest.toml | $(OUT)
	$(PYTHON) "$(SDK)/manifest.py" exports $< > "$@"

$(OUT)/imports.ld: manifest.toml | $(OUT)
	$(PYTHON) "$(SDK)/manifest.py" imports "$(SDK)/core.toml" > "$@"

$(OUT)/main.o: main.c hwprobe_proto.h $(OUT)/optional.h | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) -c $< -o "$@"

$(OUT)/main.elf: $(OUT)/main.o $(SCRIPTS) | $(OUT)
	$(ARM_CC) $(ARM_CFLAGS) $< $(ARM_LDFLAGS) -Wl,-Map,"$(OUT)/main.map" -o "$@"

$(RVX_OUT): $(OUT)/main.elf manifest.toml
	$(PYTHON) "$(SDK)/rvx-pack" "$@" manifest.toml "$(OUT)/main.elf" \
	    --prefix "$(TOOLCHAIN)" --api 2.4 --firmware 0x660eb6ff \
	    --library "$(SDK)/core.toml"

check: | $(OUT)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
	    test.c -o "$(OUT)-test"
	"$(OUT)-test"
	rm -f "$(OUT)-test"

clean:
	rm -rf "$(OUT)" "$(RVX_OUT)"
