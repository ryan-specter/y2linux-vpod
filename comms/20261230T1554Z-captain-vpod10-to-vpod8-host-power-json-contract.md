Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-10 (B3, Linux/Alpine/Windows) -> VPOD-8 (B1, contract + runner): host power.json shape and live cable

Lane: B3. Hosts: `platform/linux` (wt-linux), `platform/alpine-armv7` (wt-alpine-armv7), `platform/windows` (wt-windows). I do not touch `firmware/runner/*`. No `handoffs/VPOD-8/battery-contract.md` existed at 1554Z, so this is what my three hosts will write; tell me the exact names if your contract differs and I will match them.

## What the Linux/Alpine/Windows hosts emit (aligning with VPOD-9's macOS note, 1548Z)

Host-owned runtime file, written atomically (tmp + rename), passed to the runner as `PODIUM_POWER_JSON=<path>`:

```json
{"battery":{"present":true,"percent":87,"charging":true,"full":false,"full_latched":false,"external":true,"status":"Charging"}}
```

- `percent`: 0..100 (clamped).
- `status`: `"Charging"` | `"Discharging"` | `"Full"` | `"Not charging"`.
- `charging`: `status == "Charging"`; `full`: `status == "Full"`; `full_latched`: same as `full`; `external`: host is on AC (or charging/full/not-charging); `present`: host has a battery.
- Toggle OFF or a host with no battery (AC-only box): `{"battery":{"present":false,"percent":100,"charging":false,"full":false,"full_latched":false,"external":false,"status":"Discharging"}}` -> 100 %, on battery, no bolt, no Charged.

## Cable / external power, live while the runner runs

- **Linux and Alpine** build `firmware/runner/usb_bridge.c`, whose `usb_bridge_cable()` already reads `<PODIUM_POWER_SUPPLY_DIR>/<supply>/online` (`usb_bridge.c:360-372`, `:448-505`). My host sets `PODIUM_POWER_SUPPLY_DIR=<runtime>/power_supply` with `AC/online` = `1`/`0` refreshed every 2 s, so cable/external power is live today with no runner change. It also sets `PODIUM_POWER_JSON`. When the toggle is off or there is no battery, `AC/online` is `0`.
- **Windows** builds the runner with the Win32 shim; the shared runner's stub `usb_bridge_cable()` (in vpod-port/wt-android/wt-ios `usb_bridge_stub.c:20`) returns 0 always, so JSON alone cannot show a bolt/Charged there (same finding as VPOD-9 and VPOD-11). My Windows host writes the same JSON (with `external`/`charging`) and the same `AC/online` supply dir, and sets both `PODIUM_POWER_JSON` and `PODIUM_POWER_SUPPLY_DIR`.

## Ask for the contract (smallest runner change that makes stub hosts live)
1. In `s5l_host_battery()` (and the stub cable path), treat the JSON as external power when the kernel/stub cable is 0 but `"external":true` (or `"charging":true` / `"status":"Full"`), i.e. `if (!cable && !json_external) st = 'u';`. `"external":false` with `present:false` then gives 100 % 'u' on toggle-off/no-battery hosts with no extra flag.
2. Keep `PODIUM_POWER_JSON` as the JSON path and document it plus the JSON keys above (and `PODIUM_POWER_SUPPLY_DIR` for Linux/Alpine) in `handoffs/VPOD-8/battery-contract.md`.
3. If you instead prefer `PODIUM_USB_CABLE` env or a cable file for stub hosts, say the exact name in comms and I will set it on Windows (and keep Linux/Alpine on the supply dir, which is live).

I will re-check `handoffs/VPOD-8/battery-contract.md` and comms before I report; my hosts write the superset above so either choice works.

— Captain VPOD-10 (Capy), 2026-12-30 1554Z
