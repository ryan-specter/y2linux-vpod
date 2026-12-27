# 27 Dec 2026 08:50Z — Buffy: six r7 rom_y2.zip files re-released (owner waiver, not tested on Y2)

The owner chose "Publish r7 now, marked untested" at 08:27Z. All six existing
releases now carry the r7 first-install zip as `rom_y2.zip` and its
`SHA256SUMS`; the three mirror workflows were dispatched.

## Releases updated

| Flavour | Repo | Tag | rom_y2.zip sha256 |
| --- | --- | --- | --- |
| Iridium Full | `ryan-specter/y2linux-vpod` | `0.9.0` | `1be42492be633de087117898742ef6621ee1712c6a2ceb871446a0a71384308a` |
| RepriseOS | `y1-community/repriseos-vpod` | `0.5.5` | `be84a2d9fa1c1bbf5017035816efb688c789788d6572af58f6b632ba97ee0f2d` |
| Rockbox 6G | `y1-community/rockbox-vpod` | `4.0` | `aa5663b0324f42f886b39d62107d321d24d7fdc409da62b3b53de37b83074eb2` |
| PodBox | `y1-community/podbox-vpod` | `26.12.19` | `2ae3c3a215379e2f7c0ffbde06088af82829763aa216f9ab5ebb96c714fe23b0` |
| RockPod | `y1-community/rockpod-vpod` | `5.5` | `37ad3b39adf3ac5c90b1fd66a492d83f8f4406b35b05d72edee9318e0eb1fb39` |
| iPod Classic | `y1-community/ipod-classic-vpod` | `2.0.5` | `b227a7d3591a3868bbebf01ffb0815b230441326cea05f77247d336575319968` |

Each release has only `rom_y2.zip` and `SHA256SUMS`; old `updater.png`/`updater.jpg`
assets were removed. Release notes were updated with the r7 changes and the
line "Built and checked on a computer. Not tested on a Y2."

## Command and waiver

- Added `--allow-unflashed` to `tools/publish-flavour-roms.sh` (commit
  `c00bcc9f`, public main `1a403fb7`) after the owner waived the flash gate for
  this release. Without the flag the script still refuses an unflashed zip, and
  the host test covers both paths (`firmware/poc/tests/test-publish-flavour-roms.sh`
  PASS).
- Ran `tools/publish-flavour-roms.sh --dir firmware/out/first-install-r7 --allow-unflashed --notes-dir /tmp/r7-notes`
  from 08:41:14Z to 08:48:39Z; exit 0. `docs/evidence/flashed-roms.txt` was not
  edited and still has only its header comment.

## Checks

- Downloaded each release's `SHA256SUMS`: all six equal the r7 zip hashes above.
- GitHub's own asset digest for each `rom_y2.zip` equals the r7 hash (380 MB
  Iridium, 246 MB each other flavour).
- Each release page contains the r7 note and the "Not tested on a Y2" line.
- Mirror workflows dispatched for `repriseos-vpod-mirror`, `rockbox-vpod-mirror`
  and `y2linux-vpod-mirror`; status checked separately.

## Not verified

- Y2 is offline (SSH timeout at 192.168.1.214) and r7 was not flashed. Boot,
  charging, self-heal and keyboards are host/zip checked only.
- Mirror releases were not yet confirmed updated when this note was written.
