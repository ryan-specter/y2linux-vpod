# t44u-chg first-install Colima, 2026-12-23

Colima first-install of the six live `rom_y2.zip` packages in `firmware/out/first-install-t44u-chg/`. Host runner `runner-host` md5 `453c0fbc`. Packaged ARM runner `ba50ddb8`. No zip rebuild. Guest percent NOP was not applied.

## SHA-256

Local zips match live GitHub `SHA256SUMS` (`sha256-match.txt`, rechecked 21:42Z):

| flavour | sha256 |
|---|---|
| Iridium Full | `0d825e53…15c5` |
| RepriseOS | `f49c09a2…cde7` |
| Rockbox 6G | `7602e652…ed3c` |
| PodBox | `02e796b6…b74e` |
| RockPod | `f396ccba…5c8d` |
| iPod Classic | `243c5fb2…c0f5` |

## Payload

`inspect/payloads.json` plus `inspect/followup.txt`.

- Conduit `6455caf7`: Don't connect, Use this version, Choose a Network, Get More, keyboard prompt. No `dbg_hang`. No owner `authorized_keys`. Seed `ssh_no` present.
- Seed runner `ba50ddb8`. Drive `103a842e`. Classic patch `e993b927`, 10 words, no `19ec80`. Body word at loaded `0x19EC80` is `1a000009`.
- Reprise/Full: `reprise.bin` `b090a433` + osos `9e550058` + 20 `.rvx`. Rockbox forks: `/.rockbox` plus the fork folder and plugins. Classic: osos only.
- Charging HAL: ARM `mov r3,#7` / `strb [r6,#2118]` after charge letters `c`/`f`/`r`. Map rows `mmio-pmu-mbcs1-bit2` and `pmu-mbcs1-usbpres`.

## Colima boots

Assigned space on every card: Y2Linux 816 MB, vPod 3276 MB. Guest volumes reported nonzero free space. Reprise boots placed 99064 B CFW. Classic boot placed 0 B CFW.

| case | fs | free MB | firmware that drew | frames |
|---|---|---|---|---|
| RepriseOS windows | vfat | 3246.1 / 3259.8 | Reprise, 20 ext, Language then iPod / Photos / Voice Memos | 32 |
| RepriseOS mac | hfsplus | 3233.2 / 3260.0 | same | 30 |
| Rockbox windows | vfat | 3231.5 / 3258.8 | Rockbox 4.0 splash and Files menu | 93 |
| PodBox windows | vfat | 3195.8 / 3258.8 | PodBox Music menu | 106 |
| RockPod windows | vfat | 3209.7 / 3258.8 | Rockbox splash and Cover Flow menu | 400 |
| Classic windows | vfat | 3258.1 / 3258.8 | retail osos Language then iPod / Photos | 27 |
| Full windows | vfat | 3108.8 / 3258.8 | Reprise default, 20 ext, all three Rockbox forks on the card | 31 |

These first-install boots set `VPOD_USB_VBUS=0`, so the status bar is the battery icon, not the cable bolt.

## Host tests

- `test-onboarding-offline.sh` PASS
- `test-drive-hfs-journal.sh` PASS
- `test-ssh-password.sh` PASS (five rows)
- `test-classic-patch.py` PASS (10 words on reprise, osos, reprise-0.5.5)

## Y2

21:31Z: `192.168.1.197` ping 0% loss. SSH permission denied (publickey,password). Camera `cam-y2.png` and `cam-y2-now.png` show the real iPod Classic Connected. Y2 not clearly in frame. Classic dual-unit pair not filmed. Y2 not flashed.
21:43Z: `192.168.1.197` ping 100% loss.

## Not verified

Y2 onboarding, Get More / keyboard GUI, guest Settings About free-space screen, USB passthrough, media play, Classic charging bolt on these VBUS=0 boots, real Classic dual observation.
