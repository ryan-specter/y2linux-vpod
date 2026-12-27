# Builds usb-sync-charge.rvx. `tools/build-rvx` supplies SDK, CROSS_COMPILE and
# EXTRA_CFLAGS and puts the shared helpers beside this folder as ../shared.
main_SOURCES := main.c ../shared/radio.c ../shared/host.c
include $(or $(SDK),$(error set SDK to an unpacked RVX SDK))/rv.mk
