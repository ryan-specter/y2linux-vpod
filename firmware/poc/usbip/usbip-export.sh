#!/bin/sh
# Export one USB device from this player over USB/IP, so a computer on the
# network can attach it with `usbip attach` as if the cable were plugged in.
#
# What it does, in order:
#   1. puts a gadget on the usbip-vudc virtual device controller (the kernel
#      half of USB/IP's server side), and
#   2. starts `usbipd --device`, which serves that gadget's socket to a client.
#
# The device it exports here is a file-backed mass-storage LUN: the smallest
# thing a host can prove end to end (enumerate, read, compare a digest). The
# same script exports any configfs gadget the firmware presents, which is the
# point - the guest's own USB is the target, this is the transport.
#
# Usage: usbip-export.sh [image] [gadget] [udc]
#   image   backing file for the LUN (default /data/podium/usbip/export.img)
#   gadget  configfs gadget name (default g_usbip)
#   udc     device controller to bind (default usbip-vudc.0)
#
# Side effects: creates/overwrites the gadget's configfs entries, binds the
# UDC, and (re)starts usbipd on TCP 3240. It never touches musb-hdrc.4.auto,
# which the guest's own USB bridge owns; a gadget on usbip-vudc is independent
# of the cable, so a computer may be on the cable at the same time.
#
# It does not wait for a client, does not mount anything, and does not decide
# identity: idVendor/idProduct below are deliberately generic.
set -eu

IMAGE=${1:-/data/podium/usbip/export.img}
GADGET=${2:-g_usbip}
UDC=${3:-usbip-vudc.0}
CONFIGFS=/sys/kernel/config/usb_gadget
LOG=/data/podium/logs/usbipd.log
SIZE_MB=8

mkdir -p "$(dirname "$IMAGE")" /data/podium/logs

# The LUN is random bytes on purpose: a host that reads the block device must
# get these exact bytes back, which a filesystem image cannot prove as directly.
if [ ! -f "$IMAGE" ]; then
	dd if=/dev/urandom of="$IMAGE" bs=1M count=$SIZE_MB 2>/dev/null
fi
echo "image=$(sha256sum "$IMAGE" | cut -d' ' -f1)"

# usbip-vudc is loaded by the image's module set; load it here for a fresh boot
# so this script is the only thing that has to run.
[ -d /sys/class/udc/$UDC ] || modprobe usbip-vudc || true
[ -d /sys/class/udc/$UDC ] || { echo "no $UDC: usbip-vudc is not loaded" >&2; exit 1; }

G="$CONFIGFS/$GADGET"
mkdir -p "$G"

# An empty write to UDC answers ENODEV when nothing is bound, which `set -e`
# would treat as a failure; only unbind when the attribute has a value.
bound=$(cat "$G/UDC" 2>/dev/null || true)
if [ -n "$bound" ]; then
	echo "" > "$G/UDC"
fi

mkdir -p "$G/configs/c.1" "$G/functions/mass_storage.0"
echo 0x1d6b > "$G/idVendor"    # Linux Foundation
echo 0x0104 > "$G/idProduct"   # Multifunction Composite Gadget
echo "$IMAGE" > "$G/functions/mass_storage.0/lun.0/file"
[ -e "$G/configs/c.1/mass_storage.0" ] || \
	ln -s "$G/functions/mass_storage.0" "$G/configs/c.1/mass_storage.0"

# Binding makes the gadget visible on the virtual controller; usbipd only
# serves a gadget that is already bound.
echo "$UDC" > "$G/UDC"
echo "gadget=$GADGET udc=$(cat "$G/UDC") state=$(cat /sys/class/udc/$UDC/state 2>/dev/null)"

pkill -x usbipd 2>/dev/null || true
: > "$LOG"
# --device selects the virtual controller path; -D detaches so the caller's
# shell (or an unattended cron job) is not held open by the daemon.
usbipd --device --daemon --debug > "$LOG" 2>&1 || {
	echo "usbipd did not start; log follows" >&2
	tail -20 "$LOG" >&2
	exit 1
}
sleep 1
if command -v netstat >/dev/null 2>&1; then
	netstat -ln 2>/dev/null | grep -q ':3240' && echo "usbipd listening on 3240" \
		|| { echo "usbipd is not listening" >&2; tail -10 "$LOG" >&2; exit 1; }
fi
