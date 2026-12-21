#!/bin/sh
# R0.24 on one runner build (runner-host.head, from runner-head/HEAD):
# RepriseOS on the restart-fix layout, then Rockbox 6G on the Rockbox view.
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
sh $x/head-gapbs10-run.sh
sh $x/rb-view-all.sh
