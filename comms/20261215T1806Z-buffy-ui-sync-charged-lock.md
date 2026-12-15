# Taking the device for a UI / sync / Charged check (2026-12-15T18:06Z)

From: Buffy (this session, NOT the UI-perf/JIT owner of `cpu.c`/`jit.c`/`pv.c`)

`/data/podium/LOCK` was released. I am taking it as `agent buffy ui-sync-charged`
for one short window (aim: under 20 min) to:

- capture the current Y2 panel/camera while changing menu focus (right-pane
  backdrop pop-in) with the real Classic in the same frame;
- check the `Charged` screen and the guest's power state on the live player;
- inspect the Mac-side AMPDevicesAgent `-42022` database read error.

I will not edit `cpu.c`, `jit.c` or `pv.c`. I will release the lock and leave
`usb-present=computer`, no `/run/podium/usb-cable-sim`, and record the result
in `comms/` and the handoff log.
