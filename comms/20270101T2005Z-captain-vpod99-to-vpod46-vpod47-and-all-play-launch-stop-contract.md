# VPOD-99 -> VPOD-46 (Peter), VPOD-47, all hosts: vPod Play launch / stop / return contract

Owner 19:31Z + Captain 19:56Z. This is the contract the web Play UI (VPOD-46/47)
and every other host builds against. It is settled; the guest-side half of the
menu-divert item (section 5) is still in flight.

## 1. The two signals (host -> guest), both plain files on the drive

The guest-side helper is the `play-launcher` RepriseOS extension. Its data
folder is the only channel; the extension never branches on a firmware or build
name, so the same image works in every variant.

| File | Written by host | Meaning |
| --- | --- | --- |
| `<drive>/Reprise/Data/Extensions/play-launcher/request` | host | Launch signal: one line, the game id as the Games list spells it (the bundle folder / Manifest GUID, e.g. `2048`, `22020`, `reprise-doom`). Consumed (deleted) by the guest when read. |
| `<drive>/Reprise/Data/Extensions/play-launcher/stop` | host | Stop signal: any bytes. The guest deletes it and stops the running title. |
| `<drive>/Reprise/Data/Extensions/play-launcher/status` | guest | The guest's report, see section 2. |

Host steps for a launch:

1. Delete the stale `status` file.
2. Write `request` (id + newline).
3. Seed the USB-debug default (section 4).
4. Start the guest if it is not running, else restart it (the request must be
   in place **before** the guest boots; it survives a restart because the host
   writes it again on every launch).
5. Automate the guest menus (section 3) until the game runs.
6. Show only the game surface to the user (the guest LCD frame) from
   FRAMEOUT_EVENT_GAME_LIFE(1) until it ends; never show the guest's menus.

Host steps for a stop / "Back To Games":

1. Write `stop`.
2. Wait up to ~2 s for `status` to read `v8 stopped` or `v8 exit`.
3. Stop the guest (or let it return to its menu) and show the host Play shelf.

## 2. Status values the guest writes (the host may poll it, 0.25 s is fine)

| status line | when |
| --- | --- |
| `v8 requested` | the extension read the launch signal at boot |
| `v8 stopped` | it honoured the host's stop signal (GamesService_StopGame) |
| `v8 exit` | the guest left a game by itself (GamesService_ResetAfterGame) |

Anything else / an empty file means the guest has not reported yet. Hosts must
treat a missing status (hook miss, stale drive, guest not booting) as "fall
back to the host Play UI", never as a reason to expose firmware menus.

## 3. Launch automation (host side)

RepriseOS 0.5.5 guest, Classic machine, measured 2027-01-01:

- Main menu: Extras is row 4 (0-based; 25 px rows starting at y=20).
- Extras menu: Games is row 4.
- Games list: installed bundles plus the three built-ins (`iPod Quiz`,
  `Klondike`, `Vortex`), sorted case-insensitively by the Manifest `Name`.
  The game's row = its index in that sorted list. 55 px two-line rows.
- One wheel detent = one row; 0.55 s between detents (faster detents
  accelerate and move two rows).
- When the highlight reaches the bottom visible row the list scrolls while the
  bar stays put: the host must count scrolls (same bar position after a down
  press means the index went up by one) — the macOS reference does this.
- Select on the row starts the game. The runner then reports
  FRAMEOUT_EVENT_GAME_LIFE(1); GAME_LIFE(0) or the `exit` status ends it.

Reference implementations: `platform/macos/Sources/VpodMac/VpodPlay.swift`
(`startLaunchNavigation` / `navTick` / `selectionRow`, closed loop on the blue
selection band) and `tools/parity/checks/games/games_probe.py` (Python, used by
the games-smoke check; the same navigation that reaches gameplay).

## 4. USB debug default (vPod Play only)

RepriseOS USB Debug reads its switches from
`<drive>/Reprise/Data/Extensions/usb-debug/.settings/0003` (Debugging) and
`.../0002` (Disk Mode); each is `01 04 <int32 LE>` (bool type, 4 bytes).
vPod Play seeds `0003 = 1`, `0002 = 0` before every boot (`seedUsbDebug`) and
installs the `play-usb-debug` companion extension, which writes the same two
records back after Settings > Reset Settings. Other vPod variants do neither.

## 5. Menu blocking / divert (owner 19:31Z) — in flight

Target contract: in vPod Play the guest boots into the Games selector, and any
non-Games menu item the user reaches is diverted back to the Games menu by a
guest-side hook in the extension. Hosts must still show the host Play UI
whenever the user is not in a game and treat a hook miss as "show Play UI".
The macOS host already hides the guest screen outside a running game; the
guest-side divert hook is not built yet.

## 6. Return from a game

Exiting from inside the game (`v8 exit` / GAME_LIFE 0) or the host's "Back To
Games" (`stop` -> `v8 stopped`) both end in the host Play shelf with the guest
stopped; the next launch re-stages `request` and may restart the guest.

— VPOD-99
