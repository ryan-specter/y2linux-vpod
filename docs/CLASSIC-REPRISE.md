# The Classic guest, its extensions and its updates

The iPod Classic guest is Apple's 2.0.5 software running on the Y2 inside the
vPod, either as **retail OS** (the plain OS image) or as **RepriseOS** (the same
image with the community firmware's patches and extensions). Both are the same
machine, disk and panel; only the body the runtime starts differs.

## What ships in the tree

`firmware/guest/classic-2.0.5/` holds the guest set, tracked so a fresh clone
boots the Classic software without an IPSW or an installer:

| File | Role |
| --- | --- |
| `osos.bin` | Apple 2.0.5, decrypted — retail OS and the base of the CFW body |
| `reprise.bin` | the RepriseOS body the runtime prefers when it exists |
| `extensions/*.rvx` | the release's core extensions plus our `reprise-update.rvx` |
| `REPRISE-VERSION` | which release the set came from, with its bundle digest |
| `MANIFEST.sha256` | every file with its SHA-256 |

`tools/classic-inputs` checks the list; a changed or missing file fails the
build instead of shipping a different guest.

`firmware/make-flash-package.py` stages the set into the data image at
`/data/podium/guest/classic/` and seeds the extensions for the on-player
updater. `tools/make-firmware-disk.py` writes the tracked extensions into the built
guest disk at `/Reprise/Extensions/`, where RepriseOS reads them at boot; this
is the default, and `--rvx DIR` selects a different set (`--no-rvx` skips it).
`tools/test-classic-disk` builds a disk and reports any tracked `.rvx` that is
missing; it runs in `tools/test-all` and prints `SKIP` when the build cache is
absent.

## One disk, three folders

- `/Reprise/Extensions/` — the `.rvx` files. RepriseOS loads every one at boot.
- `/Reprise/Data/Extensions/<id>/` — each extension's writable folder.
- `/Reprise/Firmware/reprise.bin` — the body, opened read-only by extensions
  that need the stock artwork.

The two-way host bridge (data hypercall `0x101`, request files and the shared
volume) is described in `docs/IRIDIUM-REPRISE-BRIDGE.md`.

The Iridium side cannot run guest code and the guest cannot open a socket, so
the two sides talk through the guest's own volume. That is the whole update
protocol: one request file, one tool.

## Updating, three ways

1. **From the Iridium menu.** Apps & Software → **Update RepriseOS** runs
   `iridium-reprise-update --update`: it asks GitHub for the latest published
   release, downloads the bundle, verifies every blob against its own SHA-256
   and installs the extension set and version marker into the guest disk. It
   refuses while the guest runs, because writing the volume under a live guest
   would race its filesystem.
2. **From RepriseOS.** Settings → **Update RepriseOS** (the
   `reprise-update.rvx` row) writes
   `/Reprise/Data/Extensions/reprise-update/request`. On the next start the
   Iridium updater sees the request, performs the update above and removes it.
   This is the only hand-off that needs no network in the guest.
3. **At build time.** `tools/fetch-reprise` refreshes
   `firmware/guest/classic-2.0.5/extensions/` and `REPRISE-VERSION` on the
   build host, so an image always ships the set it was built from.

### What is verified, and how

Each piece below was run on 2026-12-11 and its output is quoted here, so the
next session starts from a measurement and not from a claim.

**The tracked set.** `firmware/guest/classic-2.0.5/` holds the files that
`MANIFEST.sha256` names — `osos.bin` (10,634,496 bytes), `reprise.bin`
(10,719,044), `REPRISE-VERSION` and the `.rvx` set, including the vendor
`bluetooth.rvx`, the rebuilt `wifi.rvx` (click-wheel password entry) and
`youtube-music.rvx` (device sign-in, Liked Music, playlists and search via
`iridium-youtube-ctl`). `tools/classic-inputs` prints one `ok` per file. It now
also fails on a file
the manifest does not name (`unlisted <name>`), because an input nobody lists is
an input a fresh clone does not have; `firmware/poc/tests/test-classic-inputs.sh`
proves both refusals on a two-file fixture.

**The extensions in the built image.** `tools/make-firmware-disk.py` prints one
line per file as it lands, then the image's shape:

```
  extension           eu-volume-limit.rvx (552 bytes) -> /Reprise/Extensions/
  ...
  extension           reprise-update.rvx (872 bytes) -> /Reprise/Extensions/
  firmware partition  block 63 (ATA LBA 504), 23373 blocks
  image directory     block 68 (ATA LBA 544); header 0x104 = 0x4000, image offset 0x5000
  data volume         block 23436 (ATA LBA 187488), 65536 blocks
  extensions          11 .rvx in /Reprise/Extensions
```

`mdir` on the data volume of that same image lists `reprise-update.rvx 872`
and the rest of the tracked set beside the four extensions the base data image
already carried (15 files, 219,088 bytes in the folder).

**The release the build resolves.** `tools/fetch-reprise --check` printed
`v0.5.3: 27 assets`, which is the tag in the tracked `REPRISE-VERSION`
(`"tag": "v0.5.3"`, `"version": "0.5.3"`). A real fetch into a scratch folder
printed `v0.5.3: 10 extensions -> /tmp/irx/state` and wrote ten files whose
first four bytes are `RVX0`, byte-for-byte the sizes the tree tracks.

**The two update paths.**

- *Iridium:* `firmware/poc/podium-conduit.c:1360` adds the row
  `Update RepriseOS` under `Apps & Software`; the page at `:3086` runs
  `iridium-reprise-update --update` and shows its last line. `--status` on this
  machine printed `latest  v0.5.3`. When the release host cannot be reached it
  prints `offline  <error>` and `fallback  <seed path>` instead of a traceback,
  which is what a player without Wi-Fi shows.
- *RepriseOS:* `firmware/rvx/reprise-update/main.c` adds one Settings row after
  Legal; it writes `request` into
  `/Reprise/Data/Extensions/reprise-update/`, and `request_pending()` in the
  Iridium tool is what reads it. `firmware/poc/tests/test-iridium-reprise-update.py`
  asserts both the pending and the cleared state.

**Atomic install, carry-forward and rollback.** `install()` does not copy over
the live folder. It stages the set in `Reprise/Extensions.new`, hashes every copy
against its source, renames the live folder to `Extensions.old`, and only then
moves the staging folder into place. A copy that does not match, or a source with
no `.rvx`, removes the staging folder and leaves the installed set untouched.

Two rules came out of running it against a real image:

- **An extension the release does not ship is kept.** The built image carries
  `reprise-update.rvx`, which no release ships; replacing the folder wholesale
  deleted it, together with the vendor `bluetooth.rvx` and `wifi.rvx` on a stock
  data volume. Both paths now copy forward every `.rvx` the new set does not
  contain, and hash what they carried.
- **The release tag moves with the set.** `/Reprise/reprise-version` is written
  on install, its previous contents are kept in `Extensions.old`, and
  `--rollback` restores it or removes it when the previous set had none, so the
  version the guest reports always names the files that are live.

`Extensions.old` is the rollback point and
`iridium-reprise-update --rollback` puts it back. The test drives the accept case,
the corrupt-bundle refusal, the carry-forward, the rollback, the tag and the
empty-source refusal.

**Updating a disk image with no root.** `--image IMG` writes through mtools at
the volume's own FAT offset, so a build host, a CI job or a user without root can
update a disk image file. `fat_offset()` had to learn the disk's block size
first: the built image writes its partition table in 4096-byte blocks (data
volume block 23436 = ATA LBA 187488), so the old `start * 512` landed inside the
firmware partition and every mtools call answered `init :: non DOS media`. It now
tries both units and takes the one whose first sector carries a FAT boot record.

The whole cycle, run on 2026-12-11 against an image built by the clone's own
tools (`tools/make-firmware-disk.py --minimal-data`):

```
BEFORE:   album-artists.rvx appearance.rvx clicker-modes.rvx dsp.rvx
          equalizer.rvx eu-volume-limit.rvx file-info.rvx homebrew.rvx
          iap-auth-bypass.rvx playback-queue.rvx reprise-update.rvx
          tag: mtype: File "::/Reprise/reprise-version" not found
update:   ok	repriseOS v0.5.3: 10 extensions installed into /tmp/clone-disk.img
AFTER:    the same eleven names, tag: v0.5.3
rollback: ok	rolled back to 11 extensions
FINAL:    the same eleven names, tag: mtype: File "::/Reprise/reprise-version"
          not found
```

The ten downloaded files hash to the tracked ones, because the tracked set *is*
release v0.5.3, so this run shows the tag and the folder rather than a byte
change. A second run with one byte flipped in a copy of `appearance.rvx` shows
the bytes: after the install the image read
`0787c9aa0f2fc923d9a24d8837d6c3bbf62d79722560300031f3f0946b94c8de`, and after
`--rollback` it read
`90fa04ac36f8544c7ad661212eac83ff0426631e61c96eaf8ac1bf52d8e9ee0e` again — the
tracked file's own hash.

**Not verified:** nothing here has run on the player. The mounted path
(`/media/sd/.vpod/classic-disk.img`) still needs root, so it was exercised on a
directory tree and, through the same `fat_offset()`, on the image; the RVX row
has not been pressed on hardware, and the panel's rendering of the update page
is unobserved.

## What an update can and cannot replace

A published release is not a finished OS image. From 0.5.5 it is a signed
manifest (`manifest.json`, Ed25519, `manifest.json.sig`) and blobs named by
their SHA-256; the OS component is a recipe and a data blob that turn Apple's
decrypted 2.0.5 OS image into the release file `reprise.bin` (a 2048-byte
header, then the body). The other components (the NOR template, the USB
helper, the companion) are for a real iPod's flash and are not used here.
Extensions are no longer in the release: each is published in the RepriseOS
extension catalog. So:

- the **OS body** is built on the player: `iridium-reprise-update.sh --update`
  downloads the latest release, checks the manifest signature against the
  release key the image carries (`/data/podium/guest/classic/repriseos-release.pem`)
  and every blob against its name, runs `reprise-assemble` on the kept
  `osos-2.0.5.body`, installs the result in `/data` (the old body is kept as
  `reprise.bin.prev`) and on the vPod volume, and keeps the release files in
  `/data/podium/guest/classic/release/`;
- `iridium-reprise-update.sh --assemble` rebuilds the body from those kept
  files with no network, then installs the seeded set;
- the **extensions** come from RepriseOS's own catalog.
  `iridium-extension-catalog` reads it on the player, checks each package's
  size and SHA-256 against the catalog, and installs, updates or lists what is
  there; Settings > Apps & Extras > RepriseOS Extensions is its page, and
  Update RepriseOS runs its update after the OS. The catalog itself carries no
  signature, so what vouches for it is the HTTPS connection to RepriseOS's
  repository. An extension the owner removed stays removed. A release up to
  0.5.3 still brings its own set, which is installed from the release.

Our own packages are published in `repriseOS-extensions/packages/` in this
repository (`ryan-specter/y2linux-vpod`, mirrored to
`y1-community/y2linux-vpod`) and are merged over the RepriseOS catalog, so an
own id wins. Every first-install image also embeds them at
`/data/podium/own-extensions/`. An own extension release may carry a Linux
payload (rootfs tar.gz) for programs, scripts or dependencies; YouTube Music
carries its helpers this way, and `S90conduit` restores them after a rootfs
update. Rockbox add-ons are installed into every `.rockbox` and `.rockbox-*`
profile. RepriseOS **Get More... > Update Extensions**, Iridium Get More and
Quick Menu Get More run the same `iridium-install --update-all` backend (bridge
op 40). See [EXTENSIONS.md](EXTENSIONS.md) for the schema, payload workflow,
tests and release steps.

This is stated plainly rather than hidden: a row that claims to replace the
whole firmware while only reinstalling extensions would be a lie on the panel.

## Building our own extension

```sh
REPRISE_SDK=/path/to/rvx-sdk tools/build-rvx
```

The SDK's make rules cannot take a path that contains a space, so the tool
builds in a space-free temporary directory and reaches the SDK and the ARM
toolchain through symlinks. It selects the toolchain in
`firmware/.cache/tools/` when none is on `PATH` and adds `-mfloat-abi=soft`,
because the ARM926EJ-S has no VFP. The result is
`firmware/rvx/reprise-update/build/reprise-update.rvx`, bound to the
2.0.5 firmware id `0x660eb6ff` — the digest prefix of the tracked `osos.bin`,
which is why the file can only load on this OS.

## Not verified

- No update has run on the player; the tool's disk paths were exercised on the
  host against a disk image this tree built, not on
  `/media/sd/.vpod/classic-disk.img`, which needs a root mount.
- The RVX builds and packs (`RVX0`, five core imports), but it has not been
  loaded by RepriseOS on the player, so the Settings row and the request file
  are unobserved on hardware.
- The on-player body build and update (`reprise-assemble`,
  `iridium-reprise-update.sh --update/--assemble`) ran on the host against the
  real 0.5.5 release files with the network and volume stubbed
  (`firmware/poc/tests/test-reprise-update-sh.sh`), not yet on the player.

## Building from a clone

Three build inputs are not tracked. Everything else — the guest set, the 11
extensions, the tools — is in git.

1. **Classic firmware image**, 95,735,808 bytes, SHA-256
   `9450c5b51f8785d41c1eef041eac3c7a521d0b325d730f591759b49d041086aa`.
   `tools/fetch-classic-firmware` verifies the cache, a `--url` release asset or
   an IPSW member, refuses a size or hash mismatch, and never writes a partial
   file. **No release asset with this hash is published yet**; the `--url` route
   is ready but unexercised, and the IPSW route needs the 2.0.5 IPSW.
2. **The unpacked Y2Linux first-install folder**, e.g.
   `firmware/.cache/flash/Y2Linux-1.0.0-beta.9.3.42-first-install-vpod/` in the
   commands below. It supplies `metadata/kernel.config`, the boot images and
   the base images; substitute the release you have.
3. **The kernel modules** built from that config. The release kernel does not
   ship them.

```sh
tools/fetch-classic-firmware            # verify the cached firmware image
tools/make-firmware-disk.py disk.img    # firmware + data volume + tracked .rvx
tools/test-classic-disk                 # every tracked .rvx in /Reprise/Extensions

# Kernel modules. WORK_DIR must not contain a space: the kernel Makefile
# refuses a source directory with one.
firmware/poc/kmod/kernel/build-modules.sh \
    "$PWD/firmware/.cache/flash/Y2Linux-1.0.0-beta.9.3.42-first-install-vpod" \
    "$PWD/firmware/poc/kmod/kernel" /tmp/kmod-build
cp /tmp/kmod-build/out/*.ko firmware/.cache/kmod/

# Package. --ipsw only satisfies the guest-source flag (the cached Video IPSW
# is enough for that); the Classic set comes from
# --classic-osos/--classic-reprise/--classic-rvx defaults, and the extension
# list is DEFAULT_RVX in tools/make-firmware-disk.py.
python3 firmware/make-flash-package.py \
    --release firmware/.cache/flash/Y2Linux-1.0.0-beta.9.3.42-first-install-vpod \
    --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
    --out firmware/.cache/pkg-check --no-zip --no-owner-key
```

Run from a fresh `git clone` of `origin/main` on 2026-12-11, that first pair gave:

```
$ tools/classic-inputs
14 files ok in /tmp/clone-main/firmware/guest/classic-2.0.5

$ tools/fetch-classic-firmware --from <cached Firmware-38.9.0.5>
ok	.../firmware/.cache/classic/qemu/Firmware-38.9.0.5: 95735808 bytes, sha256 9450c5b51f8785d41c1eef041eac3c7a521d0b325d730f591759b49d041086aa

$ tools/make-firmware-disk.py --minimal-data /tmp/clone-disk.img
  firmware partition  block 63 (ATA LBA 504), 23373 blocks
  image directory     block 68 (ATA LBA 544); header 0x104 = 0x4000, image offset 0x5000
  data volume         block 23436 (ATA LBA 187488), 65536 blocks
  extensions          11 .rvx in /Reprise/Extensions
```

`--minimal-data` is the switch that removes the third non-git input; without it
the builder wants the stock `classic-disk.img` and says so in one line. The
firmware image is still needed, which is what step 1 supplies.

Two things fixed in this pass, both found by running the clone build rather than
reading it: `tools/make-firmware-disk.py` was committed mode `100644`, so the
documented command failed with `Permission denied` on a fresh clone (it is now
`100755`), and its two missing inputs raised a `FileNotFoundError` traceback
instead of a line naming the tool (both now print one line).

`build-modules.sh` builds 11 modules for the release's kernel version. The
authoritative staged set is `KMOD` in `firmware/install-vpod.py`: ten modules,
each loaded by code in this tree — `loop` (`iridium-desktop:151`,
`iridium-vpod:260`), `uinput` (`iridium-desktop:438`,
`iridium-pointer.c:133`), `nls_utf8`/`hfsplus` (`S90conduit:326-327`),
`raw_gadget` (`podium-usbd:488`, `bridge-session.sh:17`), `usb_f_uac1`
(`podium-usb:1278`), the `usbip` trio (`tools/S91usbip:9-18`, a manual deploy
that reads `/data/podium/kmod`) and `y2_udebug` (`S85user-debug:26`). The
eleventh, `usb_f_hid.ko`, is built but not shipped: no code loads it yet
(`docs/MODES.md`: built, not loaded), so it is reserved for the accessory HID
role, and it is the one entry in `UNSHIPPED`, beside `KMOD`. The release's
base seed does carry an older `usb_f_hid.ko`; this installer does not add one.
The installer checks each staged module's vermagic.
`firmware/poc/tests/test-kmod-set.py` compares the builder's copy list with
`KMOD` plus `UNSHIPPED` in both directions and fails naming the module and the
side it is missing from; `tools/test-all --only test-kmod-set` runs it, and it
needs no kernel build or network. `fuse.ko` and `overlay.ko` are **optional** — they never load on this
kernel (`backing_file_*`/`exportfs_*` are not built in) — so a package builds
with the `build-modules.sh` output alone.

The package carries the Classic set as a **seed** in `Y2DATA.img`. The guest
disk that RepriseOS reads is built from that seed with the repo's own tool:

```sh
PKG=<the built package folder>
debugfs -R 'rdump /podium/guest/classic/extensions /tmp/seed-ext' "$PKG/Y2DATA.img"
CLASSIC_DISK_JSON=1 python3 tools/make-firmware-disk.py /tmp/guest-seed.img \
    --rvx /tmp/seed-ext/extensions
# The first line is JSON; mdir takes its data_offset after @@.
mdir -i "/tmp/guest-seed.img@@<data_offset>" '::/Reprise/Extensions'
```

The build prints the staged images and writes
`firmware/.cache/pkg-check/Iridium-1.0.0-beta.9.3.42-r1-first-flash-vpod/`
(`Y2ROOT.img`, `Y2DATA.img`, `BOOTIMG.img`, `RECOVERY.img`, scatter files).
Checked on a build made from an empty cache with only the 11
`build-modules.sh` modules:
`/usr/bin/iridium-reprise-update` is mode `0755` in `Y2ROOT.img`, the built
`/usr/bin/podium-conduit` contains the `Update RepriseOS` row, `Y2DATA.img`
carries `reprise.bin`, `osos-2.0.5.body` and the 11 tracked `.rvx`, the seed
holds all 11 modules at `/usr/share/podium/seed/podium/` (`kmod/` plus
`y2_udebug.ko`), and the
guest disk built from that seed lists all 11 under `/Reprise/Extensions`
(`mdir`: `15 files 219 088 bytes`, including `dsp.rvx`, `homebrew.rvx` and
`reprise-update.rvx`). `tools/test-classic-disk` prints `SKIP` when the
firmware cache is absent; `tools/test-all` reports it as skipped.
