# 2026-12-25 18:27Z Y2 SSH and camera

MacBookAir, Grok, read only. LOCK left alone.

- Mac `date -u` 18:27:47Z. Player `Fri Dec 25 18:27:48 UTC 2026`.
- `tools/y2 ssh` with unsandboxed network: guest=stopped, wifi_ip=192.168.1.214, LOCK=`grok video-freeze 1798221525`.
- Sandboxed `ssh` to the same address: `Operation not permitted`.
- `/run/y2/power.json`: 93 %, Charging, 4153271 µV, `full_latched` false.
- Processes: podium-conduit 12417, podium-usbd 5997. No emulator, runner, or splash.
- md5: runner-y2 `a75b759f`, conduit `c6b6b7b1`, splash `7f901a77`, emulator `3308bb5c`.
- Camera `cam-y2-1828.png`: panel dark. Backlight `y2-backlight` brightness 0 of 32 at 18:28:22Z.
- `tools/panel-shot`: read 0 of 691200 bytes from `/dev/fb0`.
- Classic not in frame. Mic not used.
