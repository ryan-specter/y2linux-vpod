# Two panel captures from 2026-12-05

Framebuffer captures of the player's panel, taken on 2026-12-05 during the
change that made the power model report the cable honestly. They had been left
in a scratch folder on the desktop, and the handoff note cited one of them by a
`/tmp` path that no longer existed. Both are committed here.

The **Source** column: `read` means the image was opened and looked at on
2026-12-10.

| File | md5 | Source | What it shows |
| --- | --- | --- | --- |
| `y2panel5.png` | `38a41fd6d7e507bcb70abf41cbb3e9d5` | read | The Classic main menu on the panel: `iPod` title, Music, Photos, Videos, Extras, Settings, Shuffle Songs, with the battery indicator. This is the screen the firmware shows instead of "FireWire connections are not supported" once the model reports the cable. |
| `y2panel6.png` | `6a57f35f1ffc5672f99c3991f7c6cea7` | read | The `Charging` screen: a battery with a lightning bolt. The same change's other visible result, the state the firmware enters on cable power. |

Both are 480x360, the panel's own size, so they are captures of the framebuffer
rather than photographs of the screen.

The third capture of that set, which the old note named as y2panel3, is **not**
in this folder: no copy of it exists in the repository, in `/tmp`, or in the chat
attachment store, and it did not survive. The handoff note in `AGENTS.md` now says so and points at
`y2panel5.png`, which is the Connected-screen capture from the same day.
