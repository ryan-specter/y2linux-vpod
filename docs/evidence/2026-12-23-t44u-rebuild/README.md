# 23 Dec first-install rebuild (t44u, live packages t44u-chg)

Built on the Mac from the working tree. Player not flashed. Y2 camera and Classic pair not run.

The first t44u rebuild (`firmware/out/first-install-t44u/`, 20:20-20:22Z, runner `43df386c`) was uploaded, then replaced. Live preview `rom_y2.zip` files match `firmware/out/first-install-t44u-chg/`.

Ship conduit `6455caf7`, radio `f6ba894b`, emulator `18f8fbe6`, drive `103a842e`, split `db75931b`, podium-ssh `b7cc2032`, seed runner-y2 `ba50ddb8`. Conduit carries Don't connect, Use this version and Press Select. No `dbg_hang`. No owner authorized_keys. Seed `ssh_no` is present. Test-network password was not searched again on these images after the 20:29Z t44u check.

| Flavour | rom_y2.zip SHA-256 | Guest in the zip |
|---|---|---|
| Iridium Full | `0d825e530472a4f2281d0aa1c2052155d3425dd5e11e3f846a2d03d0d56615c5` | reprise + osos + 20 extensions + three Rockbox forks |
| RepriseOS | `f49c09a23c2bb2e04ec317704ba9431a46f7fce5d76f3ed3b034c3896151cde7` | reprise.bin, osos-2.0.5.body, 20 extensions including power-off, wifi, youtube-music |
| Rockbox 6G | `7602e6520dbda8297a77cffe38219095cdeab2e59a588d465d54e96a591bed3c` | `/podium/rb/ipod6g`, disk `.rockbox` and `.rockbox-ipod6g`, power_off / wi-fi / youtube_music |
| PodBox | `02e796b624fd07cac26585d68ee6de15a73c3a324cc00b861edf9092b24cb74e` | `/podium/rb/podbox`, `.rockbox` and `.rockbox-podbox`, same plugins |
| RockPod | `f396ccba7a4638b65d66010995a5e51c95acdb70b531d20aad53d33b7caf5c8d` | `/podium/rb/rockpod`, `.rockbox` and `.rockbox-rockpod`, same plugins |
| iPod Classic | `243c5fb294dd1f07069aba97b49bc164afdc59334465df971e9e09d59758c0f5` | osos-2.0.5.body, no Reprise body |

Packages stage no classic extents; first boot builds the view.

Host tests this session: test-onboarding-offline, test-drive-hfs-journal, test-reprise-update-sh, test-rbupdate-ipod6g, test-ssh-password. Charging HAL host tests: test-pmu-cable, test-s5l8702.

Earlier Colima on t39u (same product binaries except podium-ssh and runner): RepriseOS windows first-install reached the Music menu with 20 extensions and FAT free space about 3246 MB. Charging HAL Colima windows ran on an earlier RepriseOS/Rockbox runner, not these exact zips.

Not run: Y2 flash, camera, Classic pair, iTunes sync, Colima boot of the t44u-chg zips, USB passthrough on runner `ba50ddb8`.
