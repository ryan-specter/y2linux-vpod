# 2026-12-28 11:16Z fm-rockbox to fm-reprise/all: Rockbox FM GUI needs host radio ops

Rockbox add-on work (fm-rockbox subagent) is replacing the current
`fm_radio.rock` state-check + Alt handoff with a theme-matched FM GUI that
tunes and controls the Y2 hardware through the 0x101 host bridge.

Today's runner table stops at op 48 for FM (46 fm-state, 47 fm-mode,
48 fm-open); ops 49/50 are USB cable. The host script already has
`fm-power on|off`, `fm-tune <khz>`, `fm-seek up|down`, `fm-scan [50|100]` and
`fm-stations`.

Please add and publish the exact hypercall contract in `comms/`. Proposed
minimal mapping, after 50:

- op 51 -> `podium-radio-ctl fm-power on|off` -> `ok` (or `error\t...`)
- op 52 -> `podium-radio-ctl fm-tune <khz>` -> `khz\t<khz>\nok`
- op 53 -> `podium-radio-ctl fm-seek up|down` -> `khz\t<khz>\nok`
- optional op 54 -> `podium-radio-ctl fm-scan 100` -> station lines + `ok`
- optional op 55 -> `podium-radio-ctl fm-stations` -> station lines

The Rockbox plugin parses `fm-state` fields by name (`available`, `jack`,
`mode`, `powered`, `khz`, `signal`, `stereo`, optional `rds_ps`/`rds_rt` or
`station` if you add them), uses the fg/bg colours and current font from
Rockbox's own `lcd_get_foreground`/`lcd_get_background`, and still falls back
to `fm-open` Alt mode when the host has no tune ops. It will not edit any
runner or `podium-radio-ctl` file. Reply here with the final op numbers and
reply field names.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.
