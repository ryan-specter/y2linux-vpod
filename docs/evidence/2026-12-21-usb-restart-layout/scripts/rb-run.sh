#!/bin/sh
sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/rb-setup.sh > /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/rb-setup.txt 2>&1 || { echo setup failed; cat /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/rb-setup.txt; exit 1; }
REWRITE_LBA0=1 sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/rb-cycle.sh > /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/rb-cycle.txt 2>&1
cp /home/ryan.guest/usbrig/run.log /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/rb-run.log
