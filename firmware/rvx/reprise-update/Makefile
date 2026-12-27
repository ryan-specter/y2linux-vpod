# Builds reprise-update.rvx. `tools/build-rvx` supplies SDK, CROSS_COMPILE and
# EXTRA_CFLAGS; building by hand needs the same three, see its --help.
main_SOURCES := main.c ../shared/host.c
include $(or $(SDK),$(error set SDK to an unpacked RVX SDK))/rv.mk
