# Builds extension-manager.rvx. `tools/build-rvx` supplies SDK, CROSS_COMPILE
# and EXTRA_CFLAGS; building by hand needs the same three, see its --help.
main_SOURCES := main.c app.c library.c ../shared/working.c ../shared/job.c ../shared/radio.c ../shared/host.c ../shared/online.c
EXTRA_CFLAGS := -I../shared
include $(or $(SDK),$(error set SDK to an unpacked RVX SDK))/rv.mk
