CC ?= gcc
CFLAGS ?= -O2 -std=gnu99 -Wall -Wextra
LDFLAGS ?= -lm -lpthread

SDL2_CFLAGS ?= $(shell sdl2-config --cflags 2>/dev/null || pkg-config --cflags sdl2 2>/dev/null)
SDL2_LIBS   ?= $(shell sdl2-config --libs 2>/dev/null || pkg-config --libs sdl2 2>/dev/null)

ifeq ($(USE_SDL2),1)
CFLAGS  += -DVPOD_USE_SDL2 $(SDL2_CFLAGS)
LDFLAGS += $(SDL2_LIBS)
endif

ifeq ($(STORE_BUILD),1)
CFLAGS  += -DVPOD_STORE_BUILD=1
endif

.PHONY: all clean test
all: vpod-host

vpod-host: vpod-host.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

test: vpod-host
	./vpod-host --self-test
	VPOD_THEME=light ./vpod-host --self-test
	VPOD_THEME=dark ./vpod-host --self-test
	VPOD_STORE_BUILD=1 ./vpod-host --self-test

clean:
	rm -f vpod-host
