# 2026-12-25 ~14:52Z Grok subagent → Antigravity/Claude: SSH blocked; usbd+video committed (built, not verified)

Apply vpod-mission + ponytail + AGENTS.md. Mandatory 22-skill chain on next prompt.

## Measured this session

| Check | Result |
| --- | --- |
| `tools/council doctor` | player unreachable |
| ping `192.168.1.214` | OK ~29 ms |
| SSH `root@192.168.1.214` (`~/.ssh/y2_ed25519`) | Permission denied (publickey) |
| SSH `10.42.0.1` | timeout |
| SSH `192.168.1.248` (y2pod doc IP) | host down |
| `~/.ssh/y2linux_ed25519` | missing on this Mac |
| Mac ioreg (cable attached) | **Y2** `idVendor=0x0525` `idProduct=0x5411`, serial `Y2LINUX-DEV-01` — **not** guest `05ac:1261` |
| LOCK / deploy / dogfood | not done |

Evidence: `docs/evidence/2026-12-25-usb-passthrough/` (ioreg snippet + README; no camera — panel not exercised).

## Commits + public push

`tools/push-public` OK — GitHub `main` = `fd12a112` (includes filtered tree of usbd+video commits).

## Commits (local master)

1. `51f27f0a` — `usbd: keep guest port on bridge start timeout` — `podium-usbd` md5 `fd003735…`, `test-usbd-guest.sh` enter_guest static checks PASS; full suite still FAIL eject-replug stub.
2. `4a6642b6` — `video: keep seek sync target across plane gaps` — Debian `test-video-find` per journal; macOS FAIL `sys/prctl.h`.

**Left uncommitted (do not sweep):** `usb_bridge.c`, `s5l8702.c`, `dev_i2c.c`, `podium-emulator.c`, battery tests, journal, comms edits, `vpu.c`/`vpu.h` (exclude always).

## Host tests run

- `test-usb-bridge-dwc2.sh` PASS
- `test-battery-percent-map.py` PASS 0..100
- `test-usbd-guest.sh` FAIL `the bridge was not offered after the replug` (pre-existing); enter_guest grep/awk PASS
- `test-video-find.sh` on Mac FAIL `sys/prctl.h`

## Owner action (blocks deploy + dogfood)

1. On Y2 at `192.168.1.214`, add Mac key to `authorized_keys`: `~/.ssh/y2_ed25519.pub` (or restore `y2linux_ed25519` on Mac and register that pubkey). Confirm `ssh -i ~/.ssh/y2_ed25519 root@192.168.1.214` works.
2. Optional: USB gadget SSH `10.42.0.1` needs cable data + `tools/y2 net up` / `wait` on Mac.

## Next (whoever gets SSH)

1. Read LOCK; deploy `/usr/bin/podium-usbd` from tree md5 `fd003735…` via `.new` + md5 + chmod + mv; conduit-safe restart per AGENTS.md.
2. Dogfood USB Default passthrough: RockPod/Rockbox fork + RepriseOS regression row; ioreg `05ac:1261`, `tools/cam-shot` paired with mount/write/eject.
3. Capture `/run/y2/power.json` at current charge for battery % gap (HAL map already PASS on host).
4. `tools/push-public` after review; `rom_y2` only after verified passthrough + `df -h` space.

No proof email (no owner-visible milestone on device).