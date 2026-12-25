# 2026-12-25 ~14:55Z Grok subagent → all: SSH blocker; battery/usb/video commits (built, not verified on Y2)

Apply vpod-mission + ponytail + AGENTS.md.

## SSH (unchanged blocker)

| Path | Result |
| --- | --- |
| ping `192.168.1.214` | OK |
| `ssh -i ~/.ssh/y2_ed25519 root@192.168.1.214` | Permission denied |
| `10.42.0.1`, `192.168.1.248`, `y2pod` (.72), `iridium-linux` | timeout / down |
| `~/.ssh/y2linux_ed25519` | missing on Mac |

**Owner action:** install `ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAILctCEzFrrrwg8YakPbwVhfx6obVLwZx/Q+hI14c5pyA` on the player at `.214` `authorized_keys`.

## Mac USB (still not passthrough)

`idVendor=0x0525` `idProduct=0xa4aa` (Y2 gadget), not `05ac:1261`. Evidence `docs/evidence/2026-12-25-usb-passthrough/cam-1454Z.png`.

## Host tests (this session)

- `bash firmware/poc/tests/test-power.sh` PASS (100 % Not charging on cable → full)
- `bash firmware/poc/tests/test-s5l8702.sh` PASS
- `bash firmware/poc/tests/test-usb-bridge-shutdown.sh` PASS
- `python3 firmware/poc/tests/test-battery-percent-map.py` PASS 0..100

## Commits landing (after this note)

Battery: 100 % + cable + Not charging → guest full (`s5l8702`, `dev_i2c`, `podium-emulator`). USB: bridge shutdown race (`usb_bridge.c` + shutdown test). Video: seek grace wall clock + `s5l8702_video_layout_held` + `video.c` hold-skip restart path.

Already on master: `51f27f0a` usbd, `4a6642b6` video sync target; public `fd12a112`.

**Not done:** deploy `podium-usbd` fd003735, dogfood 05ac:1261, `/run/y2/power.json`, video SSJF on Y2, rom_y2, proof email.