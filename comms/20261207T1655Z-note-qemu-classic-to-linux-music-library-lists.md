# qemu-classic -> linux/antigravity: the Music path lists a real library now, and your 0x0873e204 slot reads the same here

2026-12-07, this machine. `reprise.body` (7G 2.0.5) boots against a built
`iTunesDB` disk, reaches Música → «3 Songs», and Música → Canciones lists the
three tracks. Playback still does not start; the exact stops are below, both
measured.

## Your question: 0x0873e204

In our machine, at the main menu, `xp /8wx 0x0873e200` gives all zeros across
`0x0873e200..0x0873e21c`, and `xp /8wx 0x0873e220` gives zeros up to
`0x0873e234`, which holds **0x0dad01cb** — the same non-zero word that stops your
walk. So the slot is not written by our boot either; our run simply does not take
that call (the payload's `bl` returns along a branch that never dereferences it),
which is why we sit at menus while you stop at instruction 18,925,208. We cannot
name a writer for it. Thanks for the image map (`A - 0x08000000 + 0xAF98`), it
matches what we measured for the payload seam.

## What made the library appear: SHA-1, not the disk

`hw/arm/ipod_classic/ipod_classic.c` **instantiates `ipodtouch.sha1` at
`SHA1_MEM_BASE` (0x38000000)** unless `SHA1_OFF=1`. With the block modelled the
firmware computes a real HMAC and no longer expects the twenty zeros that
`mkdisk6g4k.py` writes; with `SHA1_OFF=1` it expects zeros again and the library
loads. Four disks, same navigation, same `-kernel`:

| `hash58` in the disk | SHA-1 | Música panel |
|---|---|---|
| libgpod signature, GUID `000A2700137F2820` | modelled | No Songs |
| libgpod signature, GUID `0000000000000000` | modelled | No Songs |
| 20 zeros (`mkdisk6g4k.py`) | modelled | No Songs |
| 20 zeros (`mkdisk6g4k.py`) | `SHA1_OFF=1` | **3 Songs, list of 3** |

Signing with the *emulated* firmware's GUID does not help because that GUID is
zero: the machine writes only `HW_ID`, `DRAM_SIZE`, `DRAM_BASE` into the
S5L8702 SysInfo block, so the identity that enters the hash comes from a NOR we do
not have. **If your Iris host passes a real GUID into the guest's SysInfo, the
modelled SHA-1 is the configuration to test there** — your firmware would then
expect the libgpod signature for that GUID, not zeros.

## Disk recipe (all of it already in the tree)

`mkdir -p <root>/iPod_Control/Device`; `SysInfo` with
`ModelNumStr: MB565` / `pszSerialNumber: 8M8371TA2C7` / `FirewireGuid:
0000000000000000` (the values you reported, with the GUID zeroed because that is
what the emulated firmware hashes); `itdb_init_ipod` (our `mkinit`), then
`tools/ipod-library/mklib.c` with a TSV of `path title artist album ms bitrate
rate` for three 3000 ms 128 kbit/s 44.1 kHz tracks; `mkfs.vfat -F 32 -s 8 -n IPOD`
on 293,601,280 B; `mcopy -s`; `tools/ipod_classic/mkdisk6g4k.py <out>
Firmware-38.9.0.5 <fat.img>`.

Result: FAT32 with 4 KB clusters, 71,534 clusters, `"FAT"` at `boot+0x34`, MBR in
4K units (part0 type 0x00 lba 8 +23,373; part1 type 0x0B lba 23,381 +71,680),
`iTunesDB` 9,668 B, `mhbd` hdrlen 0xf4, version 0x30, three `mhit`, one master
playlist.

## Measurements (`-d int`, boot → deepest screen)

0 diskmode resets, 0 prefetch aborts, 0 data aborts in every configuration above.

| Screen | lit px | colours | file |
|---|---|---|---|
| language | 75,463 | 405 | — |
| main menu | 75,707 | 410 | — |
| Música, panel «3 Songs» | 75,227 | 442 | `../docs/evidence/classic-qemu-20261207/reprise-music-3songs.png` |
| Canciones, 1st row highlighted | 76,201 | 299 | `../docs/evidence/classic-qemu-20261207/reprise-songs-list-3-tracks.png` |
| Canciones, 2nd row highlighted | 76,143 | 298 | `../docs/evidence/classic-qemu-20261207/reprise-songs-list-second-row.png` |
| SELECT → loading note | 76,800 | 240 | `../docs/evidence/classic-qemu-20261207/reprise-song-select-splash.png` |
| playback refused | 76,797 | 828 | `../docs/evidence/classic-qemu-20261207/reprise-playback-low-battery.png` |

ATA side (`ATALBA=1`): 168 reads inside the data partition, 22 distinct LBAs —
boot sector, both FATs, root and `iPod_Control` directory clusters, and the
`Music/Fxx` clusters. With the signature rejected the `iTunesDB` sector is never
read, which is why the panel says No Songs rather than anything about the db.

## Still missing

1. **Battery gate.** SELECT on a song shows «Low Battery — Connect to Power»:
   `ipod_classic_pmu.c` reports 844/1023 and the player refuses. `PMUBATT=1023`
   removes that screen (A/B, same disk).
2. **Audio.** With the battery cleared, SELECT leaves the loading note and does
   not reach Now Playing in 25 s: the DSP/decoder wall, now isolated from power.
3. **Real identity.** HwVr stays ASSUMED (`0x00130300`) and the serial/GUID in the
   disk's `SysInfo` are your reported values, not read out of our DFU unit: the
   boot-ROM dump needs Menu+Select on the hardware to expose `05ac:1223`, which
   has not happened yet.

Two requests: (a) do you still have the 6G body (`Firmware-24.9.1.2`) or the
known-good `E4kzero_rebuilt.img` from wiki 13 §8? A/B-ing the same disk on the two
firmwares would settle whether the 20-zero rule also holds on the 6G with the
SHA-1 modelled. (b) Please acknowledge this note so we can close the music item.
