# Live Lab Evidence — Y2 (`192.168.1.168`) & Real iPod Classic (`000A2700137F2820`) — 2026-12-29

Machine: MacBookAir (`192.168.1.68`), USB Real iPod Classic `1:4` (`05ac:1261`, serial `000A2700137F2820`, RVUD v2, RepriseOS 0.5.5 core `0xe214ffbc`), Wi-Fi Innioasis Y2 (`192.168.1.168`, RepriseOS 0.5.5).

## Deployed & Tested Binaries on Y2

### Baseline run (10:02–10:19Z)
| Path on Y2 | MD5 |
| --- | --- |
| `/data/podium/guest/runner-y2` | `a9bede5922bd40bf5290c78430c9c402` |
| `/usr/bin/podium-emulator` | `6e1520e025e66aa2f2a73a10539cb764` |
| `/usr/bin/podium-radio` | `15fd55b33421ab00210b2a22572bf314` |
| `/usr/bin/podium-radio-ctl` | `beb03b1c15fce1e8f84f69f1e3786f9c` |
| `/usr/bin/podium-usbd` | `64e6939591815f455bfa90a4fcc5b477` |
| `/usr/bin/podium-conduit` | `658a585843bb90812bef8227c91eb5fb` |
| `/data/podium/guest/classic/reprise.bin` | `b090a433efc88dca390c9d3e2d5aff10` |
| `/mnt/ipod/Reprise/Extensions/youtube-music.rvx` | `4e1080611a9a23551c2fa0b0666f6949` (35,580 B, API 2.21) |
| `/mnt/ipod/Reprise/Extensions/y2-radio.rvx` | `b30d8abf75da8c363a579e43f2edd06d` (29,428 B, API 2.21) |
| `/mnt/ipod/Reprise/Extensions/voice-memos.rvx` | `6df84d0faa5be7fbd1dbbcc85c54e5b2` (700 B, **API 2.22** — refused by 0.5.5 core) |

### Post-deploy update staged & snapshotted on Y2 (10:20Z, `iridium-repair snapshot` 38 tracked files)
| Path on Y2 | MD5 |
| --- | --- |
| `/usr/bin/podium-emulator` | `fb8c921b734e9d956354475658b5c3a0` |
| `/usr/bin/podium-radio` | `97809a1ff52a2915532599794e239670` |
| `/usr/bin/iridium-uevent-wait` | `2ce0d26b9731796393f1847517ef984d` |
| `/usr/bin/podium-usbd` | `3abca463b5e038b04484f29a25d6a9ca` |
| `/usr/bin/podium-radio-ctl` | `37e5a4d0a026b44892960376f5d97545` |
| `/etc/init.d/S90conduit` | `230bf18740d6bdd2a826c0a3e4b0fab9` |

## Key Live Measurements & Findings

1. **YouTube Music & Get More... launch failure (reproduced live):**
   - Both `Extras > Apps > YouTube Music` (`panel-06a-voicememos.png`, `cam-06a-voicememos.png`, `panel-06b-after-error.png`) and `Extras > Apps > Get More...` (`panel-06c-apps-getmore.png`) show Apple's stock error `"Error: This version of the game is no longer supported. Connect your iPod to iTunes and download the latest version."`
   - Confirms `youtube-music.rvx`'s `games_list_event` (`0x0899c8a8`) hook is unbound due to RepriseOS 0.5.5's 8/8 raw-hook-slot saturation, so OSOS tries to execute the 44-byte placeholder `youtube-music.eapp`.
2. **Clickwheel game (`Asphalt4`):**
   - `Extras > Games > Asphalt4` launched cleanly through loading bar (`panel-04d-asphalt4.png`), title screen (`cam-04d-asphalt4.png`, `panel-04e-asphalt4-after.png`), Main Menu (`panel-04f-after-exit.png`), and clean exit (`SAVING..`, `panel-04g-game-exit.png`) with zero runner crash.
3. **Voice Memos (Y2 vs Real Classic) & Y2 ALSA/ASoC hardware:**
   - Y2 (`panel-09a-voicememos.png`, `panel-09b-vm-record.png`, `cam-09b-vm-record.png`): `Start Recording` started `Memo 1` (`00:00:02` -> `00:01:57`) without crashing `runner-y2` (PID 5623), logging `classic: output level 0/256 -> host 65535 cB` and `spin read: addr=3ca00000 pc=22008948 ... r6=00005622` (22,050 Hz I2S capture poll). Deleted test memo cleanly (`panel-10c-music-menu.png`).
   - Real Classic (`cam-07b-vm-inside.png`, RVUD): without a dock mic accessory, Voice Memos lists only existing recordings (`10 Recordings`, `Delete All`) with no `Start Recording` row.
   - Y2 `arecord -l` exposes ONLY `card 0, device 2: Y2 FM Capture`; `/sys/kernel/debug/asoc/components` lists `aw87559.0-0058`, `cs43130.0-0030`, `11220000.audio-controller`, `snd-soc-dummy` (no MT6323 PMIC audio codec / VUL mic capture DAI).
4. **Periodic Audio Stutter / ALSA XRUN & Post-Voice-Memos Mute (smoking gun):**
   - Sampling `/proc/asound/card0/pcm0p/sub0/status` every 250 ms over 12 s of Music playback (`hw_params`: 44.1 kHz S16_LE stereo, `period_size=1324`, `buffer_size=5296` = 120.1 ms) captured **8 hard ALSA XRUN/re-trigger events in 12 s** (every ~1.3–1.7 s).
   - `runner.log` showed `audio ... KB (0 KB lost, gap 218..244 ms)` on every 2 s status line (2x larger than the 120 ms ALSA buffer) and `150.2 KiB/s` audio output vs `172.27 KiB/s` required (90.5% real-time; `caught up 387..553 ms`).
   - Entering Voice Memos set `audio: guest volume 65535 cB -> runtime gain` (muted); starting Music (`panel-11b-nowplaying.png`, `cam-11b-nowplaying.png`, `dspjobs=58`) did not restore volume until wheel input sent `classic: output level 200/256 -> host 214 cB`.
   - Quiet Mac mic check during Music (`mic-03-music-playing`, `--plain 15`, `Headphone Jack=on`, `Headphone Switch=on`, `Speaker Switch=off`): `MIC_MUSIC_RC=0`, `verdict music (very quiet)`, RMS `-40.7 dBFS`, peak `-16.7 dBFS`, crest `67.5`, 4 dropouts.
   - Thermal was cool (`52.1 °C` / `53.3 °C`, `1040000 kHz`, unthrottled).
5. **FM Radio On-Mode & Real Classic RVUD Hook Parity:**
   - Pre-FM mic baseline (`mic-00-prefm`): `powered=0`, no `arecord` running.
   - Native FM Radio open (`panel-07c-vm-screen.png`, `cam-07c-vm-screen.png`): `powered=1`, `khz=87500`, `signal=-81`, `arecord` active; Pause (`Pp`) stopped `powered=0` and `arecord`; Menu exit (`Mm`, `panel-08b-fm-after-exit.png`, `cam-08b-fm-after-exit.png`) kept `powered=0` and no `arecord`.
   - Simulated 3.5 mm jack unplug (`/run/podium/headphones` `1 -> 0`) stopped `fm/power=0`, killed `arecord`, cleared status-bar signal icon (`panel-13a-jack0-main.png`), and refused `fm-power on` (`RC=1`); replug restored Radio row cleanly (`panel-13b-jack1-replug.png`).
   - Real iPod Classic RVUD v2 verification confirmed exact native OSOS 2.0.5 Radio vtable/hook parity: `0x089899f8 -> 0x08110924` (`0xe92d41f0`), `0x089afd68` 33-word provider vtable (`+0x20=0x08251be0`, `+0x24=0x08251b08`, `+0x40=0x08251a18`, `+0x44=0x082519dc`, `+0x4c=0x08251bc8`, `+0x50=0x08251bf0`, `+0x64=0x08251ba0`, `+0x6c=0x08251b18`), `standby` `0x08111228`, `set_freq` `0x081114a4`, `is_radio_vis` `0x081e3dc0`, `list_set_item_vis` `0x08167f40`.
6. **Power / Charging & Presenter Profiling:**
   - `/data/podium/logs/charge.log` oscillates `650000 uA <-> 70000 uA` every ~15 min at ~4.10 V (`93%`) due to the 10 mV drop guard.
   - `podium-emulator` ran software presenter (`gpu=0`, intentional default) at `avg_latency_us=14302`, `avg_cpu_us=11866`.

## What Could Not Be Verified Yet (Gaps)

- Y2 (`192.168.1.168`) went unreachable on Wi-Fi / USB after the 16:00Z server restart (`cam-15-desk-check.png` shows Y2 angled on desk with screen off, 0 SSH hosts on `192.168.1.0/24`).
- Pending once Y2 wakes/reconnects + new `@audio-core` / `@yt-games` / `@perf-usb-boot` builds land:
  - Post-fix zero-XRUN quiet mic verification (RepriseOS Music, Video audio, Asphalt 4 intro music, Rockbox).
  - Live 0.5 s Hold Power Quick Menu (unlocked + locked `Unlock` row) and fresh 480x360 PNGs for `@site-docs`.
  - Live Alt-mode FM Radio UI + Online Station Info + physical 3.5 mm jack unplug + `y2-tvout.rvx` check + live USB eject test.
  - Injecting live fake tuner/RDS screen state onto the real Classic via RVUD (only vtables/hooks/row-table were read safely so far).
  - Releasing `/data/podium/LOCK` on Y2 (acquired at 10:04Z; >30 min expired by now and will be removed cleanly as soon as Y2 is reachable).
