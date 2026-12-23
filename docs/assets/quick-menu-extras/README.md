# Quick Menu > Extras: host-render proof (2026-12-23)

Quick Menu > Extras (`f81c7a5a`, `1fc76498`) manages click-wheel games, RepriseOS games, apps, and extensions over the running guest through the same `iridium-install` backend used by Iridium's Extras and RepriseOS's **Get More...**. It never sends the owner back to Iridium. The item info page uses the theme ground, a status pill, the full description, Size and Needs rows, and a Center/OK button glyph (`81de6c57`).

These 480x360 PNGs are host renders from `podium-radio.c` inside Docker `vpod-arm`, not photographs or Y2 hardware captures.

## Screens

| Screenshot | What it shows |
|---|---|
| [08-extras-categories.png](08-extras-categories.png) | Extras category list: Click-wheel Games, RepriseOS Games, Apps, Extensions. |
| [09-clickwheel-games.png](09-clickwheel-games.png) | Click-wheel Games catalog list from `--list clickwheel`. |
| [10-item-info.png](10-item-info.png) | Item info page with version/author, description, Size, Needs, and OK/Install prompt. |
| [11-install-confirm.png](11-install-confirm.png) | Confirmation before staging the download. |
| [15-download-progress.png](15-download-progress.png) | Working page following `@progress`/`@download` lines. |
| [21-install-complete.png](21-install-complete.png) | Completion dialog telling the owner to restart to finish. |
| [22-staged-in-list.png](22-staged-in-list.png) | Catalog refreshed after staging: the item shows **Staged**. |
| [24-restart-confirm.png](24-restart-confirm.png) | One restart offer after leaving Extras with a staged item. |
| [25-restarting.png](25-restarting.png) | Restarting page after the owner confirms; the harness recorded a `guest-restart` call. |

## How it was captured

The harness build and run used scripted keys `dddddddsssssbbs` (seven downs to the Extras row, then open Extras, open Click-wheel Games, open the first item, accept its info page, confirm Install, leave the catalog, leave Extras, and accept Restart):

```sh
gcc -std=gnu99 -O2 -Wall -Wextra -Werror -Ifirmware/poc \
    -o podium-radio firmware/poc/podium-radio.c -lm -lpthread
PODIUM_RADIO_TEST=frames PODIUM_RADIO_CTL=ctl \
PODIUM_INSTALL_CTL=install-stub PODIUM_RADIO_KEYS=dddddddsssssbbs \
IRIDIUM_STATE_DIR=state IRIDIUM_UPSCALE=1 IRIDIUM_ENHANCE=1 \
IRIDIUM_THEME=light podium-radio
```

- Result: `rc=0`, 26 frames, and the control log recorded `guest-restart`.
- The harness used a deterministic `PODIUM_INSTALL_CTL` stand-in catalog (three click-wheel games, fixed info text, delayed `@progress`/`@download` lines) so the flow is repeatable without network or a mounted iPod volume. Earlier checks used the real 63-row `catalog-clickwheel.tsv` and real `iridium-install` for `--list`/`--info` and staging.
- Installed/Update/Staged state comes from the cached state file that `iridium-reprise-sync` writes at start (`6386cef8`). Docker checks confirmed extension, extension-manager, click-wheel game, RepriseOS game, app, and `Games_RO` rows; `test-reprise-body.sh` passes.

## Not verified on real hardware

- Live Y2 (`192.168.1.90`) has been unreachable since 08:14Z on 2026-12-23, so the Extras flow, install/update, restart apply, and launch have not been run on the player today.
- Applying staged items at restart needs the front end hook in `podium-emulator.c`'s `restart_requested` path (`run_game_installer()` then library sync), requested in `comms/20261223T1022Z-freebuff-to-claude-extras-restart-apply.md`.
- RepriseOS **Get More...**, YouTube Music download/progress/library ingest/playback, and game launch still need real-Y2 confirmation with panel/camera evidence.
