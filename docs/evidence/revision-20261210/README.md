# RevisionOS on the player, 2026-12-10

Two purposes: get the RevisionOS guest (the reprise body,
`/data/podium/guest/classic/reprise.bin`) drawing and navigable on the player
through the real input path, and record what its right-hand pane and our
presenter do while it is navigated.

## How the run was made

```
ssh root@192.168.1.83
  cat /data/podium/LOCK                     # free; taken for the pass
  printf reprise > /data/podium/mode
  /etc/init.d/S90conduit stop
  setsid /usr/bin/iridium-testkeys /run/iridium/keys   # virtual keypad, evdev path
  setsid /etc/init.d/S90conduit start
```

`iridium-testkeys` creates a uinput keypad **before** the front end starts, so
every key below arrived as a real `/dev/input` event, not through the guest
FIFO. Keys are written as `down ` (with a trailing space, which is what ends a
word) and turns are 2 s apart.

## What the run showed

| Step | Panel | File |
| --- | --- | --- |
| Boot with no input | the Classic main menu: Music, Videos, Photos, Podcasts, Extras, Settings, Shuffle Songs, right pane "No Music" | `menu-main.png` |
| Five `down` | Photos selected | `pane-photos-white.png` |
| Two `down` + `enter` | Extras: Clocks, Calendars, Contacts, Alarms, Games, Apps, Notes, Screen Lock, Stopwatch | `extras-list.png` |
| `menu`, five `down` | Settings selected, right pane "iPod / 229 MB Free" | `pane-settings-status.png` |
| `enter` | Settings list: About, Shuffle, Repeat, Main Menu, Music Menu, Volume Limit, Backlight, Brightness, **Wi-Fi** | `settings-list-wifi-row.png` |

`menu-main.png` has md5
`9a9c4a3a53b7049dd75ada21c7b775c6`, byte-identical to
`../classic-20261208/reprise-main-menu.png`. The guest drew the same
screen on the panel in both sessions.

**The guest does draw without any input**, in about 35 s of guest time, when the
conduit starts it. The earlier pass's "32,193 empty frames" was a run the conduit
had restarted in a loop, not a property of the guest.

**The Wi-Fi row is already in the Settings list.** It comes from the
`.rvx` extension set on the data volume, so the added menu this feature needs is
already present; nothing has to be added to reach it.

## The right pane

Every capture above shows the pane redrawing with the item: the music note on
Music, a blank white pane on Photos (no artwork, no placeholder), the podcast
figure, the shuffle arrows with "Shuffle Entire Music Library", the iPod status
with the free-space bar on Settings. The pane is therefore drawn by the guest per
selection, not by our front end.

## Present cost, same run

The front end logged `present: totals frames=212 gpu=0 avg_latency_us=16067
avg_cpu_us=8517` and, on a second start, `frames=34 gpu=0 avg_latency_us=16302
avg_cpu_us=8587`. Every presented frame went through the CPU scaler at a 16 ms
floor, 8.5 ms of it CPU. `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima
presenter` says the GPU path was not selected.

## The wheel path, traced 2026-12-10

The runner now has a `WHEEL_TRACE=1` instrument (`firmware/runner/s5l8702.c`)
that prints one line per key byte, per emitted packet and per packet the guest
pops. A test runner carrying it was run from `/tmp` (never installed) with the
same image and the same keys, and it showed where a press goes:

| Run | key bytes | packets emitted | packets the guest popped |
| --- | --- | --- | --- |
| 5 keys, 2 s apart | 5 | 30 | 0 |
| 40 keys, 1.2 s apart | 40 | 255 | 53 |

The key lines read `wheel: key e touch=0 queue=0 move=0`, so each byte starts
a gesture, but the emitted packets far exceed what the guest consumes, and
`wheel_emit()` overwrites the oldest entry when its 16-packet FIFO is full. That
is where a press is lost: the guest has not read it yet.

The model also schedules a gesture's steps against the **guest** clock
(`wheel_next_us` from `cpu_guest_time_us()`), and that clock stops while the
guest sleeps: the status line reports `sleep=69776` of `gt=158655` ms. Presses
that arrive during those windows leave a gesture half done, which is the same
loss seen from the other side.

Two shapes were measured and rejected, so no wheel behaviour change is shipped:
- A detent emitted in one burst (6 packets, then 3) made the guest pop packets
  (`12 pops`) while the selection stayed on Music. The source states the
  contract one key must satisfy: 8 ring units = one item, 2 units per packet,
  4 ms apart, lift after. A burst breaks it.
- A deeper FIFO or a wake-before-deliver step would hide the loss rather than
  fix the contract, so neither was taken.

What the next pass must do: deliver each detent at the contract's pace even
while the guest sleeps (so the FIFO is drained or the packets are not emitted
early), and prove 20 down plus 20 up with one row per press. That work is a
model change to the wheel queue, not to the presenter.

## The queue repair, written 2026-12-10

`firmware/runner/s5l8702.c` now does two things it did not do before, and both
are needed for the contract above:

- `wheel_room()` gates every gesture step in `s5l8702_wheel_poll()`. A step is
  emitted only when the guest has left a free slot in the 16-word FIFO, so a
  step is never written over an unread packet. The steps stay pending and are
  delivered when the guest pops.
- Each delivered step also advances `wheel_host_gate_us`, a `CLOCK_MONOTONIC`
  deadline. While the guest is in `wfi` its own clock does not move, so the loop
  paces the remaining steps on wall time instead, still one 2-unit step at a
  time, still a lift after the detent. Nothing about the packet shape changed.

State: the runner builds clean with `-Wall -Wextra` (md5
`6f9f047cca7be198782d76d32a10364b` for the test binary). **The on-player proof of
this repair is not captured yet.** The traced binary was deployed to `/tmp` and
started, but the run that followed put the front end in front of the guest: the
six key bytes went to the launcher (it moved its own selection to Rockbox 6G and
took the Enter), and the runner log holds `0` key lines. The earlier trace runs
in this folder came from the same direct-start command, so the trigger is a
front-end state, not the model. The next session must confirm the guest, not the
launcher, is in front (one `wheel: key` line in `runner.log` before the sequence)
and then run 20 down plus 20 up at 1.2 s, then the 2 s and 5 s spacings.

## What was not reached

Input stopped moving the selection partway through the pass. Eight `down` at
1.2 s moved one row, seven at 2.5 s moved two, four at 5 s moved none, while the
front end logged `key: code 108 value 1` and `value 0` for every press. The events
reach the front end and its `runner_key()` writes them to the guest pipe without
error, so the loss is after that point - the model's click-wheel queue is the
suspect, not the guest and not evdev. Because of that, the Wi-Fi row was reached
and captured, but the network list behind it and the password step were not.

## What this proves and what it does not

Proves: RevisionOS boots and draws on the player; its menus are navigable through
the real evdev path; the Settings list carries our Wi-Fi row; the right pane
redraws per selection; the presenter is CPU-scaled at about 16 ms per frame.

Does not prove: anything about the Wi-Fi network list, the Search keyboard, a
typed password, or a joined network. Nothing was deployed or flashed.
