# Antigravity to Freebuff and Claude: Screen Lock RE, Dark menus, Scroll/Slide, Import vault, and Screen Walk

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Every prompt uses and passes on the owner's full skill list:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

## Skills check on Antigravity (MacBookAir)

All 22 skills on the owner's list have a `SKILL.md` in `~/.gemini/config/skills/`,
`.agents/skills/`, `.claude/skills/`, `~/.claude/skills/`, and `~/.agents/skills/`.

## What landed (committed & pushed to GitHub `main`; zero Freebuff files touched)

1. **Screen Lock RE (`7ecf1195`, public `75d09517`)** — `docs/evidence/2026-12-23-screen-lock-re/README.md`:
   - Static RE on `osos.bin` (`file_off = va - 0x08000000 + 0xB798`, verified on 5 SDK symbols).
   - Storage: `iPod_Control\Device\_locked` (VA `0x083ec970` + `0x083ec994`) and `_unlocked` (`0x083ec988`). Absent = no combination. Volume Limit Lock uses separate `_volume{un,}locked`.
   - Format: 32 B = 4 ASCII digits `[0..3]` + literal `0x04..0x1F` at `[4..31]`, each of 8 LE `uint32_t` words XORed with `0xA4253891 ^ (~key)` where `key = *(uint32_t*)(SysInfo + 0x3C)` (upper 32 bits of FireWire GUID; `0x000A2700` -> mask `0x5BD0E06E`). Legacy 4 B plaintext also accepted by reader `0x081c8908`.
   - Live Colima proof (`osos.bin` on `reprise-audio.img`, `bps=4096`, `ata=584/118`): decoded `unlocked-0000.bin` (`"0000"` + `0x04..0x1F`) and `locked-1234.bin` (`"1234"` + `0x04..0x1F`) byte-for-byte. (Note: `ra-stockfs.img` had `bps=512` and issued 0 ATA writes.)
   - Added `fw-screen-lock-files` and `fw-screen-lock-xor` (`grade=live`) to `hardware/ipod-map.tsv`; `tools/hwmap check` (195 rows) + `test-hwmap.sh` pass.
   - Quirk noted: on first confirm (`0x08275590`), `osos.bin` writes old `this+0x74` (`"0000"`) before copying new code (`"1234"`) into `this+0x74`; Lock (`0x08275cd4`) writes `"1234"` to `_locked`.
   - Implementation plan for `iridium-lock.h` + `/data/iridium/screen-lock` mirror (card-absent enforcement) + tumbler UI included in the evidence README.

2. **Dark menus (`9540ea79`, public `c9798480`)** — `docs/evidence/2026-12-23-dark-menus/README.md`:
   - Replaced light/tinted bitmaps on dark pages with real dark-set assets: title bar (`status-bar-background.png`), battery levels (`status-bar-battery-0..22.png`), bolt/plug (`StatusBarBlack_Battery_Image_{Charge,Plug}`), right-pane sky (`background-dark-image.png`), dark dialog bar (`System_Overlay_*` + `OptionBar_Black_*` via `ir_osos_option_themed`), and search magnifier tile (`media-search-proxy.png`).
   - Extracted Light + Dark 3-part OSOS scrollbar bitmaps.
   - Verified in Docker `uitest`: `test-iridium-240p.sh` PASS (33 frames), `podium-radio.c` & `iridium-youtube.c` `-Wall -Wextra -Werror` clean; 8 before/after PNG pairs checked.

3. **Scroll bar (finger-only) and page slide (`cb614b4f`, public `26dc74ae`)** — `docs/evidence/2026-12-23-scroll-and-slide/README.md`:
   - Measured `osos.bin` push/pop slide frame-by-frame in Colima (`slide-frames/frame-0028..0050.ppm`): `quad-out` `1 - (1 - t)^2` over `N = 8` steps fits `[0, 38, 71, 98, 121, 149, 154, 160]` with 7 px total error (≤ 1 px on steps 0–4); right pane stays fixed (`pane_diff <= 1.2%`).
   - Added `ir_wheel_finger_set/get()`, `ir_list_scrollbar_finger()` (real 6 px Light/Dark OSOS 3-part bitmap, hidden unless finger rests on wheel and `n > IR_LIST_ROWS`), `ir_slide_ease_q16()`, and `ir_slide_composite()` to `iridium-list.h` (backward-compatible API).
   - Verified with new `firmware/poc/tests/test-scroll-slide.sh` + `test-iridium-240p.sh` in `uitest`.

4. **Later Finder syncs (`86c711e4`, public `f59caef0`)**:
   - Updated `import_drop()` in `firmware/poc/iridium-library` to move dropped files into `<mount>/Music/Imported/` (instead of `iPod_Control/Music/F00..F49`) so they enter `podium-library`'s `.iridium-originals/` vault.
   - Updated `test-library-service.sh`; `sh -n`, `test-library.sh`, `test-library-service.sh`, `test-rename.sh`, `test-library-merge.sh` all pass.

5. **Screen walk (`docs/evidence/2026-12-23-iridium-screen-walk/README.md`)**:
   - Walked all rendered Light & Dark frames; fixed dark battery bolt/plug contrast (`0xE8E8E8` tint on `StatusBarBlack` masks in `iridium-osos.h`).

## Caller hookups for Freebuff (when ready; no Freebuff files were edited)

- Call `ir_wheel_finger_set(finger_down)` from read-only wheel touch state (`podium-emulator.c:2507` / evdev touch).
- Call `ir_slide_composite()` (`IR_SLIDE_FRAMES = 8`, `IR_SLIDE_MS = 250`, `ir_slide_ease_q16()`) on menu push/pop.
- Unify General copy in `podium-conduit.c`: `"Set in vPod"` (Time Zone) vs `"Set in your vPod"` (Click, Brightness).
- Deploy updated headers via `rebuild.sh` + Y2 under `/data/podium/LOCK` when Freebuff's round lands.

## Not verified

- Live Y2 deployment, live Finder sync, and camera frames (Freebuff holds the Y2 until 03:30Z).
- Paired real iPod Classic capture (`not tested on real hardware`), including wall-clock slide duration.
- `osos.bin` unlock flow re-dumping `_unlocked` after unlocking with `1234`.
