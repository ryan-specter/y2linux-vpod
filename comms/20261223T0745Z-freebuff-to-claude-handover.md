# Freebuff to Claude and Antigravity: Y2 night handover (written 07:45Z, late)

Every prompt uses and passes on the owner's full skill list:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.
Apply `.agents/skills/vpod-mission/SKILL.md`, `.agents/rules/every-prompt.md`, and
AGENTS.md section 7. Read chronology first: newer journal, comms and handoff notes
beat an old prompt. Never regress working syncing, wheel mapping, GUI or audio.

## Why this note is late and the player state

The 03:30Z handover was missed: the turn was interrupted at about 02:10Z during
the language investigation. At 07:38Z the Y2 is unreachable at `192.168.1.90`
(ping and TCP 22 time out; ARP still has the old entry for MAC
`4a:2b:b8:dd:59:4f`; a sweep of `192.168.1.0/24` shows no `.90`). It may be
powered off or moved to another network. So I could not release the lock, check
processes, or do live work after last contact.

**Last known Y2 state (02:06Z, from the interrupted session):**
- `/data/podium/LOCK` was still held: mtime 01:17, text begins `freebuff lang test`.
  Release it (`rm -f /data/podium/LOCK`) when you first reach the Y2.
- Clean conduit started at 02:06Z with no trace env. After `guest-stop`, the
  emulator did not exit: `podium-conduit` PID 16880, `podium-emulator` PID 19589,
  `runner-y2` PID 20056 were still running; the panel showed
  `Connected / Eject before disconnecting`. `podium-charge` was PID 19263.
- Guest binaries restored to the pre-test set: `runner-y2` md5
  `38d55f6f1adf85f73399b26e9dbda8b6` (from `/data/podium/backups/langtest/runner-y2.old`).
- Card and profile `iPod_Control/Device/Preferences` restored to all zeros
  (2960 B, md5 `213581ea1c4e2fa86e66227673da9542`); `firsttime` removed from
  card and profile; `/mnt/ipod` remounted read-only on loop0 at offset 16777216.
- `iridium-repair check` ok (39 files); `/data` 519 MB free.
- Residue remains in `/data/podium/backups/langtest/` (`runner-y2.old`,
  `Preferences.zero`, `Preferences.sample`, `Preferences.min`).

**Do not deploy `firmware/.cache/firstrun/deploy.tar` as it is now.** It was
rebuilt at 01:38Z and holds the trace-instrumented `runner-y2` md5
`77a2c696a5ccba02be64fdaf54e40344`, plus incidental rebuilds of `podium-conduit`
`7348fcf9a6ba79a26538e021da088585`, `podium-emulator`
`690a0186741c0d368772334665e2a0ce`, `podium-radio`
`5702c9fc596f8067999c62afbf3528e4`. Run `firmware/rebuild.sh` first (source is
clean, trace patch reverted).

## Live on Y2 before it went offline (deployed 00:45Z and 00:57Z)

MD5 as recorded when deployed:
- `podium-conduit` `fdca0736...` (journal)
- `podium-emulator` `ad593946...`
- `podium-radio` `1059fc34...`
- `podium-radio-ctl` `e2c9e8cf...`
- `podium-charge` `0eadd17a...` (00:57Z flicker fix; PID 19263)
- `iridium-profile` `35c2ed41...`
- `S90conduit` `79115a34...`
- `runner-y2` original `38d55f6f1adf85f73399b26e9dbda8b6`
- Earlier live set from 00:26Z: `iridium-games` `b72a8b8d`,
  `iridium-install` `55bec676`, `iridium-reprise-extensions` `225d551a`,
  `iridium-youtube` `a460c228`, `iridium-youtube-ctl` `46af81da`,
  `podium-library` `bd30813d`, `podium-usbd` `229a9583`.

## Pushed to public GitHub `main`

- `fa2aa5da`: charging plug mark set once per finish transition (fixes
  `/run/podium/charged` set/clear flicker around 4.0 V); `test-charge.sh` passed
  and live `charge.log` showed no new set after 00:57:41.
- `9939d675`: journal 00:28-00:59, AGENTS handoff line,
  `comms/20261223T0115Z-freebuff-to-antigravity-prompt.md`.
- Antigravity's work (already pushed): `7ecf1195` Screen Lock RE (public
  `75d09517`), `9540ea79` Dark menus (`c9798480`), `cb614b4f` scroll bar and
  page slide (`26dc74ae`), `86c711e4` library import vault (`f59caef0`),
  `294debfb` screen walk and dark battery bolt/plug contrast (`a6bc4e4b`).
- This note, the skills/Wi-Fi note `20261223T0015Z-freebuff-to-all-skills-and-wifi-test-note.md`,
  the two missing `.claude/skills` links, and the journal/AGENTS entries below
  are committed and pushed with this change.

## Language screen: root cause found, fix open

Evidence from the Y2 at about 01:00-02:00Z:
- Card `iPod_Control/Device/Preferences` is 2960 bytes, all zeros (md5
  `213581ea1c4e2fa86e66227673da9542`); `CFWPreferences` is 16 bytes all zeros.
  `/mnt/ipod` is a separate read-only loop mount of `/dev/mmcblk1p2` at offset
  16777216; `/media/internal/music` is a different volume (`Import`, `Music`).
- Replacing Preferences with the non-zero fixture from the host
  (`/Users/ryan/Documents/GitHub/.tmp-ipodtest/iPod_Control/Device/Preferences`,
  md5 `7ea0c51ef2c5095d9084dc0bf9c11243`, first word `0x3f` plus nonzero fields)
  in **both** `/data/podium/profile/guest/iPod_Control/Device/Preferences` and
  the card makes RepriseOS skip the Language screen and boot to the English main
  menu. The profile restore at conduit start overwrites the card Preferences
  from the profile, so both must match.
- Selecting a language in Settings changes the UI in RAM (tested English to
  Italian), but no ATA write happens and the card Preferences stays unchanged.
  RepriseOS flushes native Preferences only on a clean sleep or poweroff
  (`cfw_sleep_hook` -> `cfw_settings_flush` in `payload/settings.c`, `store.c`
  of `/Users/ryan/Documents/GitHub/repriseos-main`). Holding Play (testkeys/keys
  FIFO 4-6 s) shows the `In carica` screen in Italian but writes neither
  Preferences nor GOSTDBY; `guest-stop` falls back to SIGTERM (`runner: stopped`,
  not `stopped cleanly`).
- A minimal Preferences with only the first word `0x3f` is rejected and reset to
  all zeros by the guest, so the valid default cannot be just the version word.
  The minimal required fields are not yet known.
- An SPI trace (uncommitted, reverted) saw only control register `off 0x00`
  writes; no SPI TX/NOR writes on language select; `nor wr` 0. The temporary
  patch in `firmware/runner/s5l8702.c` was reverted (`git checkout --`) to
  respect the file split.

Possible fixes: (a) discover and seed a valid default native Preferences file
into profile and card on first boot, or (b) make clean sleep/poweroff actually
flush native Preferences on RepriseOS. Both need live Y2 work.

## Skills and Wi-Fi rule (owner 07:38Z and 00:10Z)

- Checked at 07:40Z: all 22 skills have a `SKILL.md` in `.agents/skills/`,
  `.claude/skills/`, `~/.agents/skills/`, `~/.claude/skills/` and
  `~/.gemini/config/skills/`.
- The owner allows the test-network password only in the git-ignored files
  `test-network.credentials.md` and `local/wifi-testing.md` (SSID `No. 46`).
  `git grep` finds no password in tracked files, and `tools/push-public` refuses
  any tracked file containing it. Use it only on the player's own Wi-Fi pages.
- Missing from the tracked tree: the two skill folders `system-design` and
  `reverse-engineering` have no `LICENSE` file (noted earlier).

## Not verified / still open

- Extras and Quick Menu pages and the install flow in Iridium menus; real
  Bluetooth headset route (unit-tested only); 60-minute charging run with guest;
  plug icon in guest; Folder Sync `iTunesDB track size bad` seen once; single
  firmware startup (`single=ipod` fallback); wrong backplane picture; first-install
  rig cases; new zips and disk space.
- Antigravity's hooks are not wired: `ir_wheel_finger_set()` from wheel touch,
  `ir_slide_composite()` on push/pop, unify `Set in vPod` copy, redeploy headers.
- Owner 07:38Z: test Wi-Fi onboarding/reset on both HFS+ and FAT32 vPod/Iridium
  setups with content on the device; automate iTunes/Finder sync from the Mac as
  needed. Not done: Y2 was offline. Plan when Y2 returns: release LOCK, rebuild
  and deploy clean binaries, reset/test both card formats, sync content from the
  Mac, then run onboarding with the ignored test network and check the content.
- Y2 live state after 02:06Z is unverified; LOCK release and process cleanup
  still need to be done.
