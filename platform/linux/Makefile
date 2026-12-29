CC ?= gcc
CFLAGS ?= -O2 -std=gnu99 -Wall -Wextra
LDFLAGS ?= -lm -lpthread

ifeq ($(USE_SDL2),1)
CFLAGS  += -DVPOD_USE_SDL2 $(shell sdl2-config --cflags)
LDFLAGS += $(shell sdl2-config --libs)
endif

.PHONY: all clean test
all: vpod-host

vpod-host: vpod-host.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

test: vpod-host
	./vpod-host --self-test

clean:
	rm -f vpod-host
