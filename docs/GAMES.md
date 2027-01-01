# Click-wheel games: bundles, layouts and the runtime boundary

A click-wheel game is an ARM program with its resources, artwork and a manifest,
sold through the store as one `.ipg` download. The `.ipg` is a zip archive; on
the player the same bundle is a directory whose root holds `Manifest.plist`.
The iPod discovers games by scanning that directory. There is no iTunesDB row
for them, and no host service has to run while a game is played.

This document states what the volume must look like, how a bundle gets there,
and which part of playing one the current runtime can and cannot do.

## 1. What is on the volume

| Family | Directory |
|---|---|
| iPod Video 5G / 5.5G | `iPod_Control/Games` |
| iPod Classic 6G / 7G, nano 3G / 4G / 5G | `iPod_Control/Games_RO` |

Each game is one directory below that, for example:

```
iPod_Control/Games_RO/com.popcap.zuma/
    Manifest.plist
    Executables/zuma.bin
    Executables/zuma.sinf       (encrypted downloads only)
    iTunesArtwork
    ...
```

`Manifest.plist` is the record the player reads. The fields this layer uses:

| Key | Meaning |
|---|---|
| `name` | the title shown in the Games menu |
| `GUID` | the game's identity; the player keys save data by it |
| `Version` | the game's version |
| `ExecutablePath` | path to the ARM executable, relative to the bundle root |
| `DRM` | `true` when the executable is protected |

The directory name does not have to match the title. It does have to be unique
and safe on FAT32; `podium-games` uses the GUID and replaces every other
character with `_`.

## 2. Encrypted and unencrypted bundles

The executable of a store download is encrypted, and `Executables/*.sinf`
carries the signature that the player's FairPlay path validates before it
decrypts and runs the game. An unencrypted bundle has a plain executable, no
`.sinf`, and `DRM` false.

`podium-games` copies either kind byte for byte during `install` and records
which one it is. `patch` is the one command that changes a bundle: it replaces
an encrypted executable with a payload from the catalog only when the catalog's
SHA-256 matches, moves the encrypted executable, signature and manifest to a
ledger, and sets `DRM` false. `restore` copies that ledger entry back. Neither
command invents a key or re-signs a file: the payload comes from the catalog,
and the ledger puts the purchased bundle back. A bundle with no catalog row is
left alone.

An encrypted game can therefore be stored and synced now. Whether it runs is a
property of the guest OS and its crypto path, not of the copy.

### The authorisation file

The keys that decrypt a purchased game live in one file on the player:
`iPod_Control/iTunes/IC-Info.sidb`. iTunes creates it when a game is synced to
that iPod, and it is bound to the iPod's serial number: copying it to a player
with a different serial authorises nothing. The player's own FairPlay path
reads the file at launch, decrypts the executable and runs it. No tool in this
tree extracts a key, because a key removed from that file would not make the
game run on a different identity.

A vPod therefore needs the same identity and the same file. The runner already
reads a real identity from `/data/podium/real-identity`,
`/data/podium/apple-serial` and `/data/podium/firewire-guid`; the guest's USB
descriptors and the OS both use it. Put the donor's serial and FireWire GUID in
those files, copy `IC-Info.sidb` beside the games, and the guest's own
decryption path is the one that runs. On the player, the command
`podium-usb serial set SERIAL` writes the serial and pins it, so a later
profile change cannot have `serial heal` replace the number the auth file is
bound to. `tools/make-firmware-disk.py --games` copies the library and the auth
file. iTunes 10.7 is known to delete `IC-Info.sidb` on sync; keep a
copy and restore it, or lock the file. The file is device data, not source:
keep it out of the repository.

## 3. Installing a bundle

`podium-games` installs from the `.ipg` zip or from an already unpacked folder:

```sh
# A mounted vPod volume (disk mode, or the folder disk on the player)
podium-games --root /Volumes/IPOD --layout classic install Zuma.ipg

# The 5G/5.5G layout
podium-games --root /Volumes/IPOD --layout video install Bejeweled.ipg

podium-games --root /Volumes/IPOD list
podium-games --root /Volumes/IPOD verify
podium-games --root /Volumes/IPOD remove com.popcap.zuma
podium-games --root /Volumes/IPOD --layout classic status
podium-games --root /Volumes/IPOD --layout classic fetch
podium-games --root /Volumes/IPOD --layout classic patch
podium-games --root /Volumes/IPOD --layout classic restore
```

- `--root` defaults to `PODIUM_GAMES_ROOT`, then `/media/iPod`, then the
  folder disk at `/data/podium/disk`.
- `--layout auto` (the default) follows `/data/podium/usb-identity` and the
  directories already present on the volume. If neither exists it refuses and
  asks for `--layout`; guessing would put the game where the firmware does not
  look.
- `--force` replaces an installed game with the same GUID, and recovers a
  replacement that a crash interrupted between its two renames.
- `install` refuses zip members that are absolute or contain `..`, and refuses
  an `ExecutablePath` that climbs out of the bundle, so a crafted `.ipg`
  cannot write or point outside the game directory.
- The new tree is staged on the volume and renamed into place, so an
  interrupted copy is never visible as a game.

A whole library installs in one pass. Point `install` at a folder of downloads
and it installs every `.ipg` (and `.zip`) in name order, stopping at the first
refusal:

```sh
podium-games --root /media/iPod --layout classic install ./downloads/
```

`podium-games` does not write `IC-Info.sidb`; that file belongs to
`iPod_Control/iTunes`, not to a game bundle, and it is copied by the disk
builder below. `patch` removes only that game's `.sinf` and changes its own
`DRM` value; the authorisation file is untouched.

### The on-device sync pass

`iridium-vpod sync` is the path a computer sync takes. After it installs any
bundle dropped in `/media/sd/Games` or the volume's `Games` folder, it runs one
`podium-games refresh`. That command downloads `catalog.tsv` and only the
payloads for installed encrypted games, then replaces each encrypted executable
whose GUID and `ExecutablePath` have a digest-checked row. The bundle's art,
audio and resources stay where the computer put them; only the executable and
`.sinf` change, the manifest becomes `DRM false`, and the encrypted original is
kept in the ledger.

With no network the refresh fails as one line in `/data/podium/iridium-vpod.log`
and the encrypted games stay installed, so a cable-only sync still works. With
a network, a game that the computer re-synced as encrypted is playable without a
second computer pass. This is automatic replacement, not redistribution: the
catalog has the plain executables only, so the full `.ipg` (art and resources)
still comes from a bundle the owner already has. A game deleted entirely from
the volume cannot be rebuilt from the catalog alone.

The catalog base is fixed at
`https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/games/clickwheel`.
`PODIUM_GAME_BASE` overrides it for a mirror or a test. The catalog in this tree
has 123 rows and its payloads are tracked under `games/clickwheel`; a loop over
the catalog is the source of truth, not this count.

### Catalog fetch, patch and restore

`fetch` downloads `catalog.tsv` and only the payloads for encrypted games that
are already installed. Its base defaults to
`https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/games/clickwheel`;
set `PODIUM_GAME_BASE` to use a mirror or a local tree. `--catalog` selects the
cache directory. A payload whose SHA-256 does not match the catalog is refused.

`patch` reads the catalog and replaces a game's executable only when its GUID
and `ExecutablePath` have a row. A game without a row is skipped, so one pass
can cover a mixed library. The original executable, `.sinf` and manifest are
kept below `.podium-games/ledger/<GUID>` on the volume, and `restore` puts them
back. Use `--ledger DIR` to keep the originals somewhere else.

The tool needs `unzip`, `awk`, `sed` and a POSIX shell. The player ships all of
them; `firmware/poc/tests/test-games.sh` runs the same checks on a workstation,
and an earlier revision of it also ran over SSH on the Y2.

### The iTunes path

iTunes is expected to perform the same unpacking when it syncs an authorised
game: it writes the bundle below `Games_RO` (Classic/nano) or `Games` (Video)
and the firmware finds it on the next scan. That path was not exercised in
this pass; the volume layout is the part this tool can check. `podium-games`
is for bundles iTunes will not take: an unauthorised library, a preserved
archive, or a bundle copied from another player. The volume layout is
identical either way, so a game installed by one route is visible to the
other.

### Carrying a library into a built guest disk

Point `--games` at a backup of a real iPod volume (the folder that holds
`iPod_Control`) or at its `Games_RO` folder:

```sh
python3 tools/make-firmware-disk.py /tmp/disk.img --games /media/ipod-backup
```

Every child directory with a `Manifest.plist` is copied below
`iPod_Control/Games_RO/`, and `iPod_Control/iTunes/IC-Info.sidb` is copied when
the source is a volume backup. A source with no game bundle is refused before
the image is allocated, so a typo cannot produce a disk with an empty library.
The auth file is copied byte for byte and never read.

### Preinstalled RepriseOS homebrew games

Every vPod and vPod Play build is ready to play on first launch: it preinstalls
the free RepriseOS homebrew set from `games/reprise` — 2048, Bounce, Dice, Doom,
Gravity Defied, Invadrox and Spacerocks — under `/Reprise/Games` (apps such as
Dice under `/Reprise/Apps`), where the RepriseOS Homebrew extension lists them
under Extras > Games.

`tools/games-preinstall` is the shared staging step; `docs/BUNDLING.md` has the
policy. A build stages the set into `games-reprise/` in its artifact and the
host's drive helper installs those packages the first time a guest drive is
prepared, leaving any newer copy the owner installed alone:

```sh
tools/games-preinstall --variant direct --out games-reprise   # direct/sideload
tools/games-preinstall --variant store  --out games-reprise   # store variants
```

A **store** build (App Store, Play Store) presents the Doom package as
**Freedoom** — the package ships Freedoom, never the commercial WAD — so its
archive is `freedoom.zip` with the manifest `Name` rewritten to Freedoom, and
its homebrew catalogue names it Freedoom too. A store build never exposes or
preinstalls an Apple-owned click-wheel title: `tools/games-preinstall
--purge-apple DRIVE` removes Vortex, iPod Quiz, Klondike, iQuiz, Reversi,
Chinese Checkers and Texas Hold'em from a store drive, and the drive helper
runs that purge.

The Classic firmware's own default games (iPod Quiz, Klondike, Vortex) stay on
every self-installed build.

## 4. What runs today, and what does not

| Part | State |
|---|---|
| Bundle format, both layouts, install/list/verify/remove | implemented and tested |
| Catalog fetch, digest-checked patch, ledger restore, status | implemented; `firmware/poc/tests/test-games.sh` checks fetch, patch, ledger and restore |
| Sync through disk mode (`podium-usb`) | the volume is a normal iPod disk; games are ordinary files on it |
| Game discovery by a firmware that scans the directory | both layouts and the bundle shape match what the firmware scans; the Video 5G/5.5G retailOS scan is proven in this tree, the Classic scan is not yet observed; Rockbox uses its own plugins and does not read these bundles |
| Unencrypted game execution | needs a firmware that accepts an unsigned executable; the retail Video image does not |
| Encrypted game execution | the guest's own FairPlay path reads `IC-Info.sidb` and decrypts the executable; the guest needs the donor's serial for the file to be accepted. The OS's only AES driver (guest `0x0802e87c`) runs the SoC's AES engine at `0x38C00000` with a key supplied by software (key select 0, never a silicon key), and the Classic machine models that engine since 2026-12-12 (CBC, both directions, checked against the standard AES-128 CBC vectors). A request for a silicon key is refused and logged. A game launch on the Classic guest has not been observed yet |
| Classic 7G execution | The production S5L8702 machine boots the tracked 2.0.5 body and paints its Language / Welcome screen (`tools/test-classic-ui`). The main menu and a game launch are not reached, so game playback is unverified |

The working runtime is the iPod Video 5G/5.5G. The Classic 7G runtime boots
the real 2.0.5 firmware to its Language screen but does not reach its menu, so
a game launch has not been observed on either target. The volume and identity
plumbing is in place; the menu and game launch are the remaining blockers.

### The graphics API a game is built on

The Classic 2.0.5 image contains the string `OpenGL ES-CM 1.1`. That is the
GL ES 1.1 Common profile version string; the image does not name the library
that produced it. Vincent is the open-source software GLES 1.1 implementation
by Hans-Martin Will, and SourceForge's 2007 news records Apple crediting
Vincent on the new iPod nano, specifically for Cover Flow
(<https://sourceforge.net/p/ogl-es/news/2007/09/vincent-mobile-3d-rendering-library-credited-on-new-ipods/>).
The Classic shares the S5L8702 family and the same GL ES string, so Cover Flow
and the click-wheel games are software 3D, not a separate GPU: fixed point,
no hardware acceleration, running on the ARM core. On the Y2's Cortex-A7
the shortest path is native execution of that same ARM code (the runner's
template JIT already emits host ARM), not a new GLES emulator. Emulating a GPU
would add work the guest never does.

The Video image is different: its game services expose a 179-entry OpenGLES
table and put commands in the VideoCore ring, as the section below records. A
Video guest therefore needs the ring and its presenter modelled, or a T1
service that consumes the guest's GL commands; a Classic guest does not.

This is why the two machines share the HAL but not a graphics backend. The
presentation stays the firmware's: Vincent writes the guest's own framebuffer,
and `disp_compose()` copies what the guest programmed.

### Baseline: the rendering path and its frame time today (2026-12-05)

This is the number any game optimisation is measured against. Nothing was
optimised to get it.

**The rendering path a game gets: OpenGL ES, through the VideoCore command
FIFO.** The retail Video image (`osos.bin` md5 `5d4117fb…`) exports its
services to loaded applications as eight tables: `miscTBD` (15 functions),
`OpenGLES` (179), `Filesytem` (4), `Audio` (61), `Metadata` (152),
`AsyncFileIO` (17), `InputEvents` (2) and `Settings` (3). The record layout
(name, version, count, next-name pointer, functions, hash, count again) puts
the 179-entry table at `0x794a8` under `OpenGLES`. Following direct calls for
six levels, 82 of the 179 OpenGLES functions reach the GL FIFO flush
`0x27eefc` (for example `0x26c58c → 0xc7e64 → 0x27f180 → 0x27f128 → 0x27eefc`),
and **no function in any table** reaches the 2D frame flush `0x1650f8`, the
display *present* `0x286b6c`, or the 2D fill and glyph kernels. So the only
drawing interface a game is given is GL ES, which records commands into the
24 KB chip-side ring and rings doorbell `0xA5A50002` at chip `0x10000400`
(`docs/RENDERING-PATHS.md` §3).

Static evidence only. Both of Phase's executables are encrypted (8.000 bits
per byte, `DRM` true in its manifest), so which tables the game imports can't
be read. The claim is about the interface the firmware offers, not a traced
game. At depth 12 every table reaches everything through shared error and UI
code, so six levels is the bound that tells the tables apart.
`tools/api-tables.py` reproduces the table list and the counts.

**Frame time of a retail game in the layer today: none. No game frame can be
produced.** Three independent blockers, each checked on 2026-12-05:

| Blocker | Evidence |
|---|---|
| No game on the volume the guest boots | the player's library (`sdb3`, HFS+) has `iPod_Control/{Device,iTunes,Music}` and no `Games`; this Linux host mounts it read-only, so Phase cannot be installed from here |
| Store games are FairPlay-encrypted | `Phase_3167997.bin` / `Phase_3168002.bin`: entropy 8.000 bits/byte; the layer does not model the player's crypto block (§4) |
| Nothing executes the GL FIFO, and the doorbell tears down the display | `firmware/runner/dev_bcm.c:440-447`: any `0xA5A5xxxx` written to the doorbell calls `vc_publish()`, which clears every channel (`:374-381`), the 2D display channel included |

**The number a game frame would add to.** Measured live on the Y2 at
11:11Z with the retail OS running and its own USB holding the port. Runner md5
`6aeb87aa…`, front end `aa929ae4…`, CPU scaler (the default; `gpu=0`):

| Measure | Value | Source |
|---|---|---|
| host cost to present one guest frame (wall) | **14.57 ms** (avg of 2520 frames) | `present: … avg_latency_us=14566` in `/data/podium/logs/emulator.log` |
| host CPU for that present | **6.63 ms** | same line, `avg_cpu_us=6630` |
| guest frames while idle on the USB screen | 28 in 23 s (~1.2 fps; the firmware flushes only changed rows) | `presents 2572 → 2600` in `/data/podium/run/runner.log` |

So a 2D frame already spends 14.6 ms in the host present alone. That leaves
roughly 2 ms of a 60 fps budget, or 18 ms of a 30 fps budget, for the guest
to draw. A GL game has no host path at all yet: its frame time stays undefined
until something consumes the FIFO.

Not measured: a game's own frame time, the guest-side cost of drawing a frame
(the idle USB screen draws almost nothing), the Lima presenter (`PODIUM_GPU=1`),
and anything on a Classic runtime.

## 5. The Classic 7G road

The Classic is a different machine, not a different theme:

1. **S5L8702 platform** — ARM926EJ-S at `0x08000000` DRAM, 64 KiB SRAM,
   1 MiB NOR, the `0x3C……` interrupt/wheel/RNG block, LCD at `0x38200000`,
   compositor at `0x38900000`, I2S at `0x38400000`, PL080 DMA and CE-ATA.
   `docs/SYSTEM-MODEL.md` carries the register map and the RTXC task list.
2. **Boot identity** — SysCfg/NOR identity and the 2.0.5 firmware container.
   The set is tracked under `firmware/guest/classic-2.0.5` and built into the
   disk; the boot path clears the identity, ATA mount and `find_image` stages.
   The app-stage UI is the remaining wall.
3. **Display and input** — the compositor's layer descriptors, the panel push
   and the wheel's position/touch protocol. These are the game-visible blocks;
   menus alone do not prove them.
4. **Audio** — the Classic decodes in a DSP block. Games with music need that
   path replaced by Linux PCM, exactly as the Video path already does.
5. **Games** — once the OS reaches its menus, `Games_RO` is already the right
   layout and `podium-games` needs no change. An encrypted game runs only when
   the guest's FairPlay finds the donor's `IC-Info.sidb` and the same serial;
   that is the deliberate boundary.

The storage half is done so that the day the S5L8702 runtime boots, the games
are already where the OS expects them.

## 6. Rockbox's own games and demos

Rockbox is a second firmware, not an iPod game bundle: its games and demos are
`.rock` plugins under `/.rockbox/rocks/`. On the player's folder disk the
build has `games/doom.rock`, `quake.rock`, `duke3d.rock`, `wolf3d.rock`,
`2048`, `brickmania`, `chessbox`, `chopper` and the rest, plus
`demos/pictureflow.rock`, `cube.rock`, `demystify.rock`, `plasma.rock` and
`fractals.rock`. Doom and Quake need their game data (`doom.wad`, `pak0.pak`)
in the plugin's search path; none was found on the disk, so those two are
data-blocked, not runtime-blocked. PictureFlow needs album art to show covers;
whether it renders its flow with none was not verified.

The current folder disk reports "Installation incomplete" when the selector
starts its Rockbox, PodBox or RockPod builds; whether the disk's `.rockbox`
(Version 4.0) and the selector's builds form a matching set was not
established. Until that is
rebuilt, PictureFlow and the 3D demos could not be re-run in the 2026-12-07
pass. The Classic 7G runner and the Reprise 2.0.5 set are in this tree, but its
UI is not reached, so its CoverFlow/games path is not tested here.

## 7. Reproducing the checks

```sh
sh firmware/poc/tests/test-games.sh
sh firmware/poc/tests/test-games-disk.sh
```

It builds zip archives in the delivered `.ipg` shape (encrypted, plain,
one-line manifest, DRM-only, missing executable and unsafe paths), installs
into both layouts, checks `list`, `verify`, replacement and crash recovery,
removal, folder installs, a batch install and a hostile archive, and fails if
anything escapes the volume. `test-games-disk.sh` builds a two-game volume in
the shape of a real backup and reads the bundles and `IC-Info.sidb` back out of
the image; it skips without the Classic firmware cache.
