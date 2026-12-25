# Slow charge and early "full" on computer USB (2026-12-25)

Static review only; Y2 charger sysfs not read (SSH key rejected on `192.168.1.214`).

## Why Iridium showed a plug below 100 %

- `ir_osos_battery_state` treated `/run/podium/charged` and `"Not charging"` like Full.
- `podium-charge` creates `/run/podium/charged` on the first kernel `finish` sample above 4.0 V, before the platform gauge reaches 100 %.
- Fix in tree: bolt while `charging`/`Charging`; plug only for `Full`/`full_latched`, external rest (`Not charging`), or `charged` file with UI percent at least 95.

## Safe charge-speed limits (unchanged in this commit)

| Layer | Limit | Effect on Mac USB |
| --- | --- | --- |
| Kernel SDP class ceiling | 500 mA request, ~450 mA PMIC selector | Normal for a computer port |
| Owner ceiling | 650 mA default | Headroom below DCP |
| CV finish | 4.175 V, step 450→200→70 mA | Awake guest can hover below Full for hours |
| `podium-charge` at finish | Drops ceiling to 70 mA after 10 mV fall | Lets kernel end cycle; can feel "slow" while browsing |
| Nonstandard source | 450 mA cap (not stock 1100 mA) | Charge-only cables still charge, not drain |

Reaching 100 % on a sleeping Y2 with screen off is mostly kernel/platform work (`y2linux` charger policy). Raising ceilings or disabling the 70 mA guard without measured sysfs would be unsafe; any change needs live `BAT0/charging_state` traces and guest-load comparison.

## USB passthrough failure observed on Mac (14:35Z)

- Guest UI: Rockbox fork USB-connected screen.
- Host: `Y2Linux` `0525:a4aa` on `en5`, not an Apple mass-storage iPod.
- Implies Linux gadget still bound or bridge never took `BRIDGE` while guest runs; check on player: `/data/podium/usb-linux-disk`, `usb_network` flag, `/run/podium-usb.guest`, `podium-usbd` log for `guest_session` / `cannot connect`.

Not verified: deploy, replug, eject, Rockbox/RepriseOS regression matrix row.