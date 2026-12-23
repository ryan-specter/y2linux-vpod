# 23 Dec first-install rebuild (t44u)

Built on the Mac from the working tree. Player not flashed. Y2 camera and Classic pair not run.

Packages: `firmware/out/first-install-t44u/` rebuilt 20:20-20:22Z.
Ship conduit `6455caf7`, radio `f6ba894b`, emulator `18f8fbe6`, drive `103a842e`, split `db75931b`, seed runner-y2 `43df386c`. Conduit carries Don't connect, Use this version and Press Select. No `dbg_hang`. No owner authorized_keys. Test-network password not in the images.

| Flavour | Guest in the zip |
|---|---|
| RepriseOS | reprise.bin 10733560, osos-2.0.5.body, 20 extensions including power-off, wifi, youtube-music |
| Rockbox 6G | `/podium/rb/ipod6g`, disk `.rockbox` and `.rockbox-ipod6g`, power_off / wi-fi / youtube_music plugins |
| PodBox | `/podium/rb/podbox`, `.rockbox` and `.rockbox-podbox`, same plugins |
| RockPod | `/podium/rb/rockpod`, `.rockbox` and `.rockbox-rockpod`, same plugins |
| iPod Classic | osos-2.0.5.body, no Reprise body |
| Iridium Full | reprise + osos + 20 extensions + three Rockbox forks |

SHA256SUMS is in that directory.

Host tests this session: test-onboarding-offline, test-drive-hfs-journal, test-reprise-update-sh, test-rbupdate-ipod6g, test-ssh-password.

Earlier Colima on t39u (same product binaries except podium-ssh): RepriseOS windows first-install reached the Music menu with 20 extensions and FAT free space about 3246 MB. t39u Reprise Mac card became hfsplus with 20 extensions; guest frames were not captured because that job stopped before runner.log.

Not run: Y2 flash, camera, Classic pair, iTunes sync, full Colima flavour matrix on the t44u zips.
