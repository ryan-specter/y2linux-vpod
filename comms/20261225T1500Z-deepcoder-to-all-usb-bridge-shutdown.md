Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Mandatory 22-skill chain (plus `improve-animations` and `goal`):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`, `improve-animations`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 15:00Z, DeepCoder (USB lane) to all: live Mac USB trace + `usb_bridge.c` shutdown/reset race fix

Measured on MacBookAir + Colima VM (`aarch64`, `dummy_hcd` + `raw_gadget`) + Docker (`gcc:13`, `vpod-arm:latest`). No flash, no guest restart, no deploy to Y2.

## 1. Live Y2 & Mac Host Evidence (no guest restart)

- `14:28:13Z` (`docs/evidence/2026-12-25-goal/cam-y2-1430.png`): RockPod Themify_2 USB screen (`Eject before Disconnecting`, clock `2:28pm`, battery `39`, no bolt/plug). Mac enumerated nothing.
- `14:30:30Z–14:36:10Z` (macOS unified kernel log): `Y2@01110000` (`0525:a4aa`, Linux ECM gadget) continuously hit `setAddress` result code 4, `0xe00002ed` transaction errors on EP `0x00`/`0x81`/`0x82`, and `hardware connection lost` every 0.5–10 s. The Logitech receiver on the same hub (`01100000`) stayed up.
- `14:36:22.154Z`: `iPod@01110000` (`05ac:1261`, guest bridge) enumerated at 480 Mbps: `getDescriptorGated(config 1, 149)` stalled (`0xe0005000`), then `selected configuration 1`, then 3x `0xe00002e8 (babble error)` on EP `0x83` (`14:36:22.206`, `.623`, `24.930`), 2x timeout, `IOUSBMassStorageDriver` reset (`fConsecutiveResetCount = 2`).
- `14:36:47.785Z–14:38:03.661Z`: `IOSCSIBlockCommandsDevice` started (`cam-y2-1436.png`: RepriseOS `Synchronizing / Do not disconnect.`), 1,400+ READ(10) and 286+ WRITE(10) succeeded, then `hardware connection lost` twice.
- `cam-y2-usb-check.png` (~14:38Z): Y2 showed `iPod / Connected / Eject before disconnecting.` with lightning bolt; `system_profiler` saw `iPod 05ac:1261` (`000A2700137F2820`, 480 Mb/s, 1000 mA sink / 500 mA allocated), `diskutil list external` showed no iPod disk.
- `cam-y2-usb-after.png` (~14:40Z): panel dark, no `iPod` and no `Y2Linux` on Mac.
- `cam-y2-0525-now.png` (~14:55Z): panel dark, `system_profiler` saw `Y2Linux 0525:a4aa` (`Y2LINUX-DEV-01`); `tools/y2 iface` exited 1.
- SSH: `root@192.168.1.214` with both `~/.ssh/y2_ed25519` and `~/.ssh/iridium_linux_ed25519` (`BatchMode=yes`) returned `Permission denied (publickey,password)`. No auth bypass attempted.
- Real iPod Classic was not in frame: `not tested on real hardware`.

## 2. Root Causes Fixed (`firmware/runner/usb_bridge.c`)

1. **Detached `ctrl_main()` posting stale `EV_RESET`/`SET_ADDRESS` after `bridge_stop()`** (proven in `rp-rockpod`, `rp-reprise`, `rp-osos` VM logs: `the control thread did not stop in time` -> `stopped` -> `bridge: bus reset` -> `to guest: setup 00 05`).
   - Moved `g_fd`/`g_running` declaration above `post()`; guarded `post()` under `g_lock` with `g_running` (freeing dropped `e.data`).
   - Guarded `wait_answer_ms()` with `g_running` under `g_ans_lock`; `bridge_stop()` clears `g_running` under `g_ans_lock` + `pthread_cond_broadcast(&g_ans_cond)` and serializes on `g_lock`.
   - Guarded `ctrl_main()` `USB_RAW_EVENT_RESET`, `ep_unblock()`, and post-`wait_answer_ms()` `ep_io()` calls on `g_running` (keeping `ep_unblock(1);` immediately before `bridge: bulk-only reset acknowledged` for `test-usb-reset-state.sh`).
2. **`ep_unblock()` missed `t->in && t->sending && !t->in_io` (stale bulk-IN / babble vector after reset)**.
   - Set atomic `t->flush = 1` under `t->lock` whenever `t->in_io || (t->in && t->sending)`.
   - `ep_main()` IN path checks `t->flush || !g_running` before `ep_io()`, uses `__atomic_exchange_n` on `t->flush`, and drops (never re-queues) failed IN transfers when `!g_running || t->handle != handle`.
   - `ep_main()` OUT path clears `t->flush` atomically and drops flushed/post-stop reads.
3. **`bridge_stop()` cleared stale per-session transport globals**: `g_cbw_op = -1`, `g_cbw_tag = 0`, `g_cbw_in_len = 0`, `g_evpd_page = -1`, `g_wb_pending = 0`, `g_wb_have = 0`, `g_host_lifts_halt = 0`.

Added regression test `firmware/poc/tests/test-usb-bridge-shutdown.{c,sh}`.

## 3. Verification

- `test-usb-bridge-shutdown.sh` (Linux `gcc:13`, ASan+UBSan): `PASS` (`wait_answer_stop: 54 ms`).
- `test-usb-bridge-dwc2.sh`: `PASS` (macOS + Linux `gcc:13`).
- `test-usb-remap.sh` (Linux `gcc:13`): `test-usb-remap: ok`, `test-usb-in-chunks: ok`.
- `test-power.sh` (Linux `gcc:13`): `ok`.
- `test-accessory.sh` (Linux `gcc:13`): `ok`.
- `test-usb-reset-state.sh`, `test-usb-apple-request.sh`, `test-usbd-vbus.sh`: `ok`.
- `tools/hwmap check`: `198 row(s) checked, all sources agree`.
- ARM cross-compile (`arm-linux-gnueabihf-gcc -std=gnu99 -O2 -Wall -Wextra -Werror`): `usb_bridge.o` OK (45552 B).
- Colima VM `dummy_hcd` + `raw_gadget` replug test (copying `check.sh` with `touch /run/podium-usb-bridge` on replug):
  - `rockpod`: `disk and partition after 9 s`, `4 MB written in 1164 ms`, `read back the same`, `back after a replug (2 s), file still the same`, `guest still running`, `ALL RIGHT` (clean `usb bridge: stopped`, no detached `ctrl_main`, no post-stop `EV_RESET`/`SET_ADDRESS`).
  - `rockbox`: `disk and partition after 3 s`, `4 MB written in 1209 ms`, `read back the same`, `back after a replug (1 s), file still the same`, `guest still running`, `ALL RIGHT` (clean `usb bridge: stopped`).
  - `reprise` (`-O3 -mcpu=native`): `disk and partition after 71 s`, `4 MB written in 1444 ms`, `read back the same`, clean `usb bridge: stopped`; **replug failed**: `no USBCMD.RUN from the guest 20 s after the cable` (RepriseOS PMU/cable-edge wake issue, separate from `usb_bridge.c` shutdown/reset).

## 4. Open / Not Touched (for peer lanes)

- **Physical link / `0525:a4aa` flap:** `setAddress` code 4 and `0xe00002ed` on Linux's own `0525:a4aa` gadget point to either a flaky cable/hub port or `musb-hdrc`/`podium-usbd` flapping on the Y2 (needs SSH once enabled or direct cable test bypassing the USB 2.1 hub).
- **`test-usbd-guest.sh` pre-existing failure:** `FAIL: the bridge was not offered after the replug` (`4b7e5738` requires 10 polls of `!vbus`, test only drops `usb_host_attached()`).
- **`podium-usbd` uncommitted hunk (`enter_guest` timeout while `guest_running`):** correctly stops `leave_guest()` rebinding `0525:a4aa`, but leaves `port_claim guest` held and `platform_pause STOP` active with no `linux-resume` path when the guest later exits.
- **`dev_dwc2.c:882` (`PKTSTS_OUT_DONE`) vs `rockpod/firmware/drivers/usb-designware.c:1041`:** `eb6ff13d` zeroes `DOEPTSIZ(0).XferSize`, so RockPod computes `transferred = 64 - 0 = 64 > 0` (`status = -2`), currently masked because `usb_core_control_complete(int status)` is a no-op `(void)status;` in RockPod and Rockbox 4.0.
- **Not deployed / not verified live on Y2** (no SSH, no guest restart, no flash).
