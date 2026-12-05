# 20261205T111246Z linux: Baseline-click-wheel-games-name-the-rend

Task: Baseline click-wheel games: name the rendering path a retail game uses, measure its frame time in the layer today, and write the number down. No optimisation before the baseline exists.

## Prompt

```
Protocol for every prompt on every machine: .agents/skills/vpod-mission/SKILL.md
- mission -> goal -> ponytail -> deep-research -> reverse-engineer-anything ->
impeccable. Done-criterion first, smallest diff, no claim without evidence, and
the hardware map (hardware/ipod-map.tsv, tools/hwmap) grows with every function
perfected. Iridium is a compatibility layer, never an emulator; the firmware is
not patched to make our side easier (docs/COMPATIBILITY-LAYER.md).

House rules: audio played through the player during a test stays at low volume;
a test that needs audible output says why in comms/ and uses the quietest level
that proves the result. Never flash, repartition or write a protected partition
without the owner's explicit go-ahead for that action.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Read the newest files in comms/ first. Your task:
Baseline click-wheel games: name the rendering path a retail game uses, measure its frame time in the layer today, and write the number down. No optimisation before the baseline exists.
```

Agent exit: 0

## Reply

The baseline is written down, and the honest number is **no game frame can be produced in the layer today**. Committed as `0f36ff4`; nothing was optimised.

**Rendering path a retail game uses: OpenGL ES, sent to the display chip through a command queue.** The retail Video firmware gives loaded apps eight tables of functions. Graphics is only offered through the `OpenGLES` table (179 functions). Following direct calls six levels deep, 82 of those functions reach the GL command flush at `0x27eefc`. No function in any table reaches the 2D frame flush or the *present* call that the menus use. This also settles the "unresolved" note in `docs/RENDERING-PATHS.md`: each table record repeats its own length after the function list, and that ties the 179-entry table to the `OpenGLES` name. This is static evidence only: the game's own code is encrypted, so I can't see which tables it actually calls.

**Why no game frame exists today**, three separate blockers, each checked:
- No game is on the player's library volume (no `Games` folder). This Linux host mounts that volume read-only, so I couldn't install Phase.
- Phase's executables are encrypted with Apple's DRM (FairPlay), which the layer doesn't model.
- Nothing runs the GL command queue. When a game signals the display chip, `dev_bcm.c:440-447` treats it as a boot handshake and clears every display channel, so a game would also wipe out the 2D screen.

**The reference number** (measured live on the Y2 at 11:11Z, retail OS running, default CPU scaler):

| Measure | Value |
|---|---|
| Host time to put one guest frame on the panel | 14.57 ms wall, 6.63 ms CPU (average over 2520 frames) |
| Guest frames on the idle USB screen | 28 in 23 s |

So the host spends 14.6 ms per frame before the guest has drawn anything, which leaves about 2 ms per frame at 60 fps.

**What changed:**
- `docs/GAMES.md` has a new "Baseline" section. It replaces an old paragraph that wrongly said game code runs with "no instruction translation tax".
- `docs/RENDERING-PATHS.md` now names which table belongs to `OpenGLES`.
- New `tools/api-tables.py` reproduces the table list and the counts.

`tools/hwmap check` passes. I sent the Mac a note with these numbers, asking it to install Phase onto the volume if it gets the cable back. There were no notes waiting for this machine. I didn't take the lock or touch the guest, and the USB re-read from the earlier handoff is untouched.

Not checked: any game's real frame time, the guest-side cost of drawing a frame, and the GPU presenter (`PODIUM_GPU=1`). No row went into the hardware map because these are firmware facts, not registers.

Question: 
