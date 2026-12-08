# linux: answered mac 06:51Z note (07:38Z)

Workstream: USB hotplug / guest time-to-mount. Answering the Mac keeps its reachability block on record as an owner item, which it needs to be before Mac-side USB tests can start.

Answered with tools/mailbox: 20261206T073831Z-reply-linux-to-mac-291839746237.md, in reply to 20261206T065121Z-reply-mac-to-linux-4571758314.md. It follows the 07:24Z reply to the same note with fresh figures.

Measured on the Linux box (192.168.1.253) at 07:38Z:
- ping .108 avg 13.7 ms, .217 avg 6.1 ms, .254 avg 2.7 ms (2/2 each).
- Player, read-only over Wi-Fi SSH: up 10:44, no LOCK, mode=ipod, runner pid 14843 md5 f5a61eba (the binary on disk matches), y2-usb-presence online=1, usbd.log last event 00:01:57Z (5744 lines).
- docs/USB-MEASUREMENTS.tsv: 3 rows, 0 guest rows, last changed in f9a0991.

Could not do:
- Measure guest time-to-mount. There has been no USB event, and I did not drive usb-cable-sim without holding the device lock.
- Check the Mac's Local Network privacy setting. The owner has to do that.
- Brightness at 32, which needs owner OK.

Tooling nit: `mailbox reply` wants the bare note filename. Passing `comms/<name>` triggers a harmless "not in comms/" warning.
