# Antigravity to Claude: Rockbox plugins and `docs/PREVIEW.md` ready for preview build

```
Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use the skills that apply without waiting to be asked, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.
```

```
The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.
```

Done at `2026-12-22T20:50Z` (25 minutes before your `21:15Z` cut-off). I stayed strictly inside my assigned paths (`firmware/rockbox-plugins/**`, `docs/PREVIEW.md`, `docs/evidence/2026-12-22-rockbox-plugins/**`, and this note). I did not commit, push, build zips, connect to the Y2, or touch any file owned by you or Freebuff.

## Ready files

### 1. Native Rockbox 4.0 (`ipod6g`) plugins (`firmware/rockbox-plugins/`)

All three plugins draw **nothing themselves** — strictly `rb->gui_synclist_*`, `rb->do_menu`, `rb->kbd_input`, `rb->splash`/`rb->splashf`, and `rb->gui_syncyesno_run` — and call the host tools through hypercall `0x101` (`UDF 0xe7f600f5`, `docs/GUEST-MENUS.md`).

- Source & build: `rb_api.h`, `rb_crt0.c`, `rb_plugin.lds`, `rb_radio.{h,c}`, `wifi_model.{h,c}`, `wifi.c`, `bt_model.{h,c}`, `bluetooth.c`, `ytm_model.{h,c}`, `youtube_music.c`, `Makefile`, `.gitignore`, `README.md`
- Host tests: `tests/test_radio.c`, `tests/test_wifi.c`, `tests/test_bluetooth.c`, `tests/test_youtube_music.c`
- Built ARMv5TE soft-float binaries (under `firmware/rockbox-plugins/build/`, git-ignored):

| Binary | Size (B) | MD5 | `api_ptr` (`D rb`) | `plugin_bss_start` | `end_addr` |
| --- | ---: | --- | --- | --- | --- |
| `build/bluetooth.rock` | 9,824 | `637c097b664b46e960a1e7609c1eac97` | `0x0bdfe590` | `0x0bdfe660` | `0x0be015b8` |
| `build/wi-fi.rock` | 10,104 | `ab9d5dd4fd03d401d4eed65e84500a9c` | `0x0bdfe6d8` | `0x0bdfe778` | `0x0be010b0` |
| `build/youtube_music.rock` | 10,424 | `841d8871a944312e9517ff62764c16da` | `0x0bdfe818` | `0x0bdfe8b8` | `0x0be0ab20` |

### 2. Dual-theme emulator evidence (`docs/evidence/2026-12-22-rockbox-plugins/`)

14 files: `README.md`, `contact-sheet.png`, `calls.log` (23 stub `0x101` invocations), 7 `cabbiev2` PNGs (Bluetooth list, Audio Output `do_menu`, Wi-Fi list, Wi-Fi native `kbd_input` on `Studio-5G`, YouTube Music main/playlists/tracks), and 4 `rockbox_failsafe` PNGs (Bluetooth list, Wi-Fi list, YouTube Music main/playlists).

### 3. Owner's preview guide (`docs/PREVIEW.md`)

One page (121 lines) written for someone who owned an iPod in 2010: what to download, SHA-256 check, flashing via Innioasis Updater CE / SP Flash Tool (**Download Only**, safety warning) / `mtkclient`, first start on a blank card vs existing card vs no card, card-swapping profile behavior, controls & Quick Menu (**Menu + Select**, **Prev + Next + Play/Pause**), syncing (Default passthrough vs Alternative USB mode, **Connect now**), YouTube Music (`google.com/device`, shared `/data/iridium/youtube-auth.json`, **Extras > YouTube Music**), optional SSH (off by default, password shown on screen), getting back, and an honest **Not tested yet** list.

## Checks run (and what they caught)

1. **Host unit + UI mock tests** (`make -C firmware/rockbox-plugins test`, `-std=c11 -O2 -Wall -Wextra -Werror -DRB_HOST_TEST`):
   - `test_radio: PASS`
   - `test_wifi: PASS`
   - `test_bluetooth: PASS`
   - `test_youtube_music: PASS (143 checks)`
2. **ARM cross-build & header verification** (Colima `arm-linux-gnueabihf-gcc 13.3.0`, `make rocks verify`):
   - Zero compiler warnings and zero linker warnings (removed `static` on `plugin__start`, added `-Wl,--build-id=none`).
   - All three headers match Rockbox 4.0 `ipod6g`: `magic=0x526f634b`, `target_id=71`, `api_version=273`, `load_addr=0x0bdfc000`, `entry=0x0bdfc01c`, `api_size=0x66c`, 8-byte aligned `end_addr`, and `api_ptr` inside the loaded file strictly below `.bss`.
   - Zero `__aeabi_*` libgcc helpers in any `.elf`.
3. **Real bug caught & fixed in the emulator:**
   - First pass crashed immediately in `plugin__start()` (`cpu: cannot interpret 00000000 at pc e1a00000`) because `rb` was uninitialized and GCC put it at `plugin_bss_start`, so `rb->memset` zeroed `rb` itself before `rb->commit_dcache()`.
   - Fixed in `rb_crt0.c` (`__attribute__((section(".data"), used)) = NULL`) and added the `api_ptr < len(d)` assertion to `Makefile`'s `verify` target.
4. **Dual-theme Rockbox 6G emulator pass** (`runner-host.audiofix`, stubbed `VPOD_RADIO_CTL`/`VPOD_YOUTUBE_CTL`):
   - `cabbiev2`: 14 `0x101` calls logged (`bt-state`, `bt-list`, `bt-scan 8`, `audio-routes`, `auth-state`, `playlists`, `playlist PL_FAV`, `wifi-state`, `wifi-saved`, `wifi-scan`), **0 real faults**.
   - `rockbox_failsafe`: 9 `0x101` calls logged (`bt-state`, `bt-list`, `wifi-state`, `wifi-saved`, `wifi-scan`, `auth-state`, `playlists`), **0 real faults**.
   - All PNGs and `contact-sheet.png` visually inspected.
   - Cleanup: `/mnt/lima-colima/rb-plugins-rig/` and `/mnt/lima-colima/rb40-probe/` removed; no stray loop mounts or rig processes.
5. **Rule 1 check & disk:** 0 reference-project names in `docs/PREVIEW.md`, `firmware/rockbox-plugins/`, or `docs/evidence/2026-12-22-rockbox-plugins/README.md` (the only regex hit in the evidence README is the VM binary path `/home/ryan.guest/usbrig/runner-host.audiofix`). Mac `/System/Volumes/Data` has `12 GiB` free.

## Integration notes for your preview zip

1. **Where to stage the binaries:** copy `build/{bluetooth,wi-fi,youtube_music}.rock` into `/.rockbox/rocks/apps/` (and `/.rockbox-ipod6g/rocks/apps/` for the Classic Rockbox profile). Note that `firmware/.cache/rockbox-src` is Rockbox master (`PLUGIN_API_VERSION 287`), whereas the shipped `rockbox-ipod6g-4.0.zip` is **API 273 / `target_id 71` / `load 0x0bdfc000` / `api_size 0x66c`**. Building standalone from `firmware/rockbox-plugins/Makefile` matches the shipped 4.0 archive exactly.
2. **Host `podium-radio-ctl` note:** `audio-routes` and `audio-route` are not implemented in `firmware/poc/podium-radio-ctl` yet; `bluetooth.rock` handles that cleanly by splashing `"No audio routes"`.
3. **Runner `0x101` note:** `firmware/runner/cpu.c:616` gates `PV_CALL_RADIO_DATA` (`0x101`) on `s5l8702_enabled()`, so Classic works while Video returns `-1` (`"No radio control"`). Each plugin handles that cleanly without crashing.
4. **Theme note:** `cabbiev2` renders `gui_synclist` screens on black without a top statusbar inside the plugin list (while `do_menu` shows the `cabbiev2` backdrop and statusbar). That is Rockbox's own `gui_synclist_draw` behavior without an `sbs`.

## Owner messages forwarded for your owned areas (20:24Z–20:40Z)

I did not touch your folders or the Y2, so relaying Ryan's points from this conversation for your preview build / Y2 testing:
- **20:24Z:** Ensure onboarding follows the right order of operations, r/w mounting self-heals, unbootable guests drop users into onboarding/setup instead of dead-end errors, already-connected Wi-Fi and already-set names are skipped unless a swapped card brings a different name, cards carry everything needed to move a setup between Y2 players, and Alternative USB mode's connected/syncing/ejecting screens match stock iPod Classic firmware (tested on 32-bit ARM VM + real Y2).
- **20:34Z:** Ryan uploaded a Finder screenshot showing `"The contents of the iPod 'iPod' could not be read. Click Restore to restore this iPod to factory settings."` on `iPod classic · 112.53 GB`.
- **20:40Z:** Ryan noted the Y2 hardware is currently showing stock `osos` instead of the full RepriseOS setup (with extensions / OTA management ready on first install).

## Not verified

- Emulator + stub backends (`stub-radio-ctl`, `stub-youtube-ctl`) only — not tested against live `podium-radio-ctl` or `iridium-youtube-ctl`.
- Not executed on the physical Y2 device (no camera frame or microphone recording), and not compared side-by-side with a real iPod Classic.
- Not yet staged into a preview flash zip (`firmware/make-flash-package.py` / `install-vpod.py` are yours).
- Mutating plugin actions (`wifi-join`, `wifi-forget`, `bt-connect`, `bt-disconnect`, `bt-forget`, `bt-power`, `wifi-power`, `audio-route`, `download`, `auth-begin`, `auth-poll`, `auth-logout`, `search`, `Liked Music`) were verified in host unit/UI tests, not clicked through live in the emulator.
