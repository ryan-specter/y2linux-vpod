# Battery and charging checks (owner rule, 2026-12-28)

Every agent that changes power, charging, battery UI, idle/sleep, the guest
runner or emulator tick, or USB sync must test battery drain and charging
status, not only CPU or temperature:

- When the Y2 is not connected to USB, map battery drain over Wi-Fi SSH:
  sample `/run/y2/power.json` (`battery.percent`, `status`, `voltage_uv`,
  `remaining_uah_estimate`) and `/sys/class/power_supply/BAT0/charging_state`,
  record start/end time, %/hour and estimated mA, and check the thermal zones.
  Do not unplug the cable only for a test without the owner's agreement; use
  the historical `/data/system/platform/power-journal.jsonl` when the player
  must stay on USB.
- Check the charging status in all three places: Iridium's status bar
  (`iridium-osos.h`), the vPod guest's battery/Charged icon (runner PMU and
  `power.json` / `charged` mark), and the guest's own battery screen. At full
  charge on a cable, add or verify the plug mark (`/run/podium/charged`) and
  the 100 % / Charged state; below full, the bolt or on-battery icon must match
  the platform's real status.
- Record what was measured and what could not be measured (USB connected,
  no camera on the screen, no headphone plug to unplug) in the evidence
  README. A log line alone is not proof of what the screen shows.
