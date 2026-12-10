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

## What an update can and cannot replace

A published release is a set of **patches and extensions**, not a finished OS
image: the body is assembled from those patches and Apple's 2.0.5 inputs, with
each device's identity in its companion. So:

- the **extensions and the release marker** update in place, which is what the
  three paths above install;
- the **OS body** (`reprise.bin`) is produced by the vendor's installer or its
  assembler and can be replaced with `iridium-reprise-update --body FILE`;
- `tools/fetch-reprise --assemble` runs the assembler only when the full Apple
  input set is present and otherwise names the inputs that are missing
  (`aupd-body.bin`, `apple-loader.bin`, the PE32 modules). The OS image itself
  is tracked; the rest are IPSW-extracted, not committed.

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
  host with a built image, not on `/media/sd/.vpod/classic-disk.img`.
- The RVX builds and packs (`RVX0`, five core imports), but it has not been
  loaded by RepriseOS on the player, so the Settings row and the request file
  are unobserved on hardware.
- A release does not carry an assembled body, so a body update still needs the
  vendor installer or an assembly this project has not automated.

## Building from a clone

Two inputs are not tracked: the 95.7 MB firmware partition image and the
Y2Linux release folder the flash package is built on. The guest set, the
extensions and the tools are all in git.

```sh
tools/fetch-classic-firmware            # verify the cached image
tools/fetch-classic-firmware --url URL  # download a release asset, verify, install
tools/fetch-classic-firmware --from iPod_25.1.3.ipsw   # extract the member, verify
tools/make-firmware-disk.py disk.img    # firmware + data volume + tracked .rvx
tools/test-classic-disk                 # every tracked .rvx in /Reprise/Extensions
```

The pinned image is `Firmware-38.9.0.5`, **95,735,808 bytes**, SHA-256
`9450c5b51f8785d41c1eef041eac3c7a521d0b325d730f591759b49d041086aa`. The tool
refuses a size or hash mismatch and never writes a partial file into the cache.

**What must be published:** a release asset named `Firmware-38.9.0.5` with that
hash. No such asset exists yet, so the `--url` path is ready but untested; the
IPSW path works when the 2.0.5 IPSW is supplied, and refuses an encrypted or
different member by hash. Until the asset is published, a clone needs the IPSW
or a copy of that file.
