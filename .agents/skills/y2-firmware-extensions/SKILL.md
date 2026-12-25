---
name: y2-firmware-extensions
description: Use when adding an Iridium-side enhancement to an iPod Classic firmware: a RepriseOS or RevisionOS RVX extension with a Linux component, a Rockbox .rock add-on with a Linux backend, or a new bridge operation. Covers the guest/Linux split, catalogs, downloader and Update Extensions consistency, tests and upstreaming.
metadata:
  version: "1"
---

# Extensions and add-ons that talk to Iridium

An enhancement that a real iPod never had lives beside the firmware, not inside
the shared runner. This skill describes the supported ways to write it and the
Linux-side half that must ship with it.

Read first:

- `AGENTS.md` (rules 2a firmware neutrality, 2c upstream every improvement,
  3 commenting, 4/5 safety and blobs);
- `docs/IRIDIUM-REPRISE-BRIDGE.md` (the guest to Linux contract);
- `docs/EXTENSIONS.md` (our package catalog, Linux payloads, Rockbox add-ons,
  Update Extensions and first-install zips);
- `docs/GUEST-MENUS.md` and `docs/CLASSIC-REPRISE.md`.

## The split between guest and Linux

- **The guest owns the screen, wheel, audio and user's library.** It does not
  open a network socket and does not write its own volume while it runs.
- **Linux owns Wi-Fi, Bluetooth, downloads, OAuth, catalogs, mounting and
  updates.** One implementation serves both sides.
- Use the smallest bridge channel that fits:

| Need | Channel |
| --- | --- |
| Query or change radio, Wi-Fi, Bluetooth, YouTube state | data hypercall `0x101` |
| Open an Iridium page over the guest | menu hypercall `0x100` |
| Apply staged installs, then restart the guest | install hypercall `0x102` |
| Queue work that needs the volume or the next start | `request` / result files in the extension's data folder |
| Write extensions, games or catalogs into the volume | host mount while the guest is stopped |

The trap word is ARM `UDF 0xe7f600f5`: `r0` is the operation, `r1` the
argument. The host side is `env_semihost()` in `firmware/runner/cpu.c`, which
calls `s5l8702_radio_data()` in `firmware/runner/s5l8702.c` or sends a frame
event to `podium-emulator.c`. For `0x101`, the host writes the tab-separated
reply into the guest buffer; the trap return is `0` when the call completed
(and a negative code on failure), not the reply length — see
`s5l8702_radio_data()` at `firmware/runner/s5l8702.c`. On a real iPod the
extension sees no answer and must say so; do not patch the firmware core or
change the stock SDK.

## RepriseOS and RevisionOS extensions

RepriseOS extensions are relocatable `.rvx` modules with a manifest. RevisionOS
builds on the same RVX extension architecture, so the extension can be written
the same way, but its firmware target must be checked rather than assumed.

1. Start from an existing extension under `repriseOS-extensions/extensions/`
   or `firmware/rvx/`. Use the shared helpers under
   `repriseOS-extensions/extensions/shared/`:
   - `radio.c` for the `0x101` block, trap wrapper and reply parsing;
   - `job.c` for long jobs and progress;
   - `working.c` for a waiting page, `online.c` for the Wi-Fi prompt;
   - `keyboard.c` for the click-wheel text keyboard;
   - `rv_api.h`, `rv_menus.h`, `rv_ui.h` for the firmware's own screens.
2. Give `manifest.toml` a unique lowercase `id`, a `version`, `api = "2.12"`
   (or the API your SDK provides), a valid `repository`, a category and the
   module trigger. The built package targets RepriseOS 2.0.5's firmware id
   `660eb6ff`; do not reuse that id for a different firmware image. For
   RevisionOS, confirm the target firmware id and API in its SDK and guest, and
   keep a separate catalog entry or manifest if the target differs. Test that
   the extension loads on revisionOS itself, not only RepriseOS.
3. Build with the RVX SDK:

```sh
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \
  repriseOS-extensions/extensions/<id>
```

4. Test the extension on a Y2 through Iridium Full (`y2-iridium-lab`). Check
   the extension loads, its Settings/Extras rows open, its action reaches the
   Linux tool, and its error text is useful when Wi-Fi is off or the host tool
   is missing.
5. Every new extension ships maintainer documentation in its README: how iPod
   Classic firmware runs on the Y2, how it controls Wi-Fi and Bluetooth, and how
   network services such as YouTube Music work. Follow the installed UX, GUI
   and copy skills; no placeholder screens.

### The Linux half of a new extension

If the extension needs a program, script or shared dependency, put it in the
Linux rootfs and deliver it with the extension:

- Add the program under `firmware/poc/` (C or shell as the existing tools are)
  and wire it into the image through `firmware/install-vpod.py` and the normal
  ARM build (`tools/build-poc.sh`). Use existing helper tools where they fit:
  `podium-radio-ctl`, `iridium-youtube-ctl`, `iridium-install`,
  `iridium-fetch`, `iridium-vpod`.
- Put the built files in a gzipped tar of rootfs paths (`usr/bin/...`,
  `etc/...`) and reference it as the `linux` object in the extension release in
  `repriseOS-extensions/packages/catalog-v1.json`. Paths are relative to `/`,
  safe, no `..` or special files. `iridium-install --stage` downloads and
  SHA-256 checks the `.rvx` and the Linux archive; `--apply`, with the guest
  stopped, unpacks to `/data/iridium/extensions/<id>/root/`, backs up replaced
  rootfs files and records `files.list` and `linux.sha`. `S90conduit` restores
  them after a rootfs update with `iridium-install --restore-linux`.
- If the guest needs a new operation, add it to the data hypercall table in the
  shared runner and client helper, document it in
  `docs/IRIDIUM-REPRISE-BRIDGE.md` and `docs/GUEST-MENUS.md`, and add an
  operation to the job table when it is long-running (op 29 to 33 are the job
  verbs; op 34 to 37 are `iridium-install`; op 39 is power off; op 40 is
  Update Extensions). The operation must be firmware-agnostic and must not
  change existing operations. Test it with the synthetic host tests in
  `firmware/poc/tests/` and on at least two firmwares that share the bridge.

## Rockbox add-ons

Rockbox additions are ordinary `.rock` plugins in `firmware/rockbox-plugins/`.
They use Rockbox's own themed UI, not custom LCD calls, colours or bitmaps.

1. Add `firmware/rockbox-plugins/<name>.c` and update the Makefile. Keep the
   `_Static_assert` ABI checks for Rockbox 4.0 `ipod6g` (`TARGET_ID = 71`,
   `PLUGIN_API_VERSION = 273`, load address `0x0bdfc000`,
   `sizeof(struct plugin_api) = 0x66c` in `rb_api.h`).
2. Call Linux through the same hypercalls: page `0x100` values are `0`
   Iridium, `1` Bluetooth, `2` Wi-Fi, `3` Wi-Fi setup, `4` Audio Output and
   `5` YouTube Music; data calls use `0x101` with the shared operations. For
   long scans, joins and downloads use the job operations (op 29 and 30) and
   poll them while drawing Rockbox's own progress page, so the guest stays
   responsive and Menu/Back cancels. Fall back to a synchronous call on older
   bridges.
3. Build and test:

```sh
cd firmware/rockbox-plugins
make clean && make test              # host tests with a mocked plugin API
make rocks verify                    # ARM build and header checks
```

4. Package it with `python3 tools/pack-own-extensions`. This copies the built
   file into `repriseOS-extensions/packages/rockbox/` and writes
   `rockbox/catalog-v1.tsv` (id, name, version, SHA-256, size, filename).
   `iridium-install --stage rockbox <id>` and `--apply` install every staged
   add-on through `iridium-rockbox-addons`. That helper checks the build's own
   plugin header: a rockbox 4.0 ABI gets the native plugins; another fork with
   a plugin loader gets a small generated hypercall plugin carrying its own
   header; a build with no plugin loader (PodBox 26.12.19) has no profile to
   stage, which is correct. The install covers every `.rockbox` and
   `.rockbox-*` profile and the internal copy at `/data/podium/disk`. Add-ons
   update in place and are not removed by `--remove`; the next Update Extensions
   stages them again.

## Keep the downloader and update strategy consistent

Do not build a second downloader, a second progress UI or a second updater.
Every enhancement follows the existing model, the same way the RepriseOS
extension downloader does:

- Catalogs: official RepriseOS extensions come from the official catalog
  addresses `iridium-install` already reads; official homebrew games and apps
  come from the homebrew catalog. Our own packages live in
  `repriseOS-extensions/packages/` (`catalog-v1.json`, schema version 2, merged
  over the official catalog so our id wins). Rockbox add-ons have their TSV
  catalog beside it. Click-wheel games have their zip catalog. The last live
  catalog is cached under `/data/iridium` and falls back to the image copy.
- Downloads: every host download goes through `iridium-fetch` with progress on
  stdout (`@download DONE TOTAL NAME`); every tool prints `@progress PERCENT
  TEXT`; errors are one plain sentence, not a wall of log lines. The guest
  queues work and shows the host's progress or error instead of drawing its own
  download UI.
- Staging and apply: `iridium-install --stage` downloads into
  `/data/iridium/staged/<kind>/<id>.*` and verifies SHA-256 and size;
  `--apply` is the only command that mounts the volume for writing, and only
  while the guest is stopped. Never write the guest's volume while it runs.
- Small menus, one backend: the same operation is available from the Iridium
  menu, the Quick Menu and the guest's own row where it fits, and all of them
  call the same tool. `Update Extensions` exists in RepriseOS Get More...
  (job op 40, `JOB_OP_UPDATE`), Iridium Get More and Quick Menu Get More; it
  runs `iridium-install --update-all` and installs with `--apply`, restarting
  the guest through the normal path.
- Offline first: every first-install zip embeds `repriseOS-extensions/packages/`
  at `/data/podium/own-extensions/`, so a new card works without Wi-Fi. Update
  the shipped copy with `tools/pack-own-extensions` and rebuild the zips when
  the catalog changes.
- Adding a new item type or a new own extension: add it to `OWN`/
  `LINUX_PAYLOADS` in `tools/pack-own-extensions`, bump the manifest version,
  regenerate the catalog, and add it to the embedded copy. Do not edit generated
  `.rvx`, `.rock` or catalog files by hand.

## Checks and upstream

Run the focused tests that exist already:

```sh
sh firmware/poc/tests/test-own-extensions.sh
sh firmware/poc/tests/test-iridium-install.sh
sh firmware/poc/tests/test-extension-catalog.sh
sh firmware/poc/tests/test-get-more-menu.sh
sh firmware/poc/tests/test-onboarding-offline.sh
tools/classic-inputs
```

After changing an extension that is also seeded in the Classic guest set, bump
its version, rebuild the `.rvx`, copy it into
`firmware/guest/classic-2.0.5/extensions/`, update
`firmware/guest/classic-2.0.5/MANIFEST.sha256` and `REPRISE-VERSION` as
needed, run `tools/classic-inputs` and `python3 tools/pack-own-extensions`, then
run the tests above and `tools/build-poc.sh`.

An enhancement that benefits every firmware belongs upstream in
`ryan-specter/y2linux-vpod`, following `AGENTS.md` 2c and
`.github/PULL_REQUEST_TEMPLATE.md`: firmware-agnostic shared code, the extension
or add-on for the firmware-specific part, evidence on a Y2, and no regression
in the other firmwares. Firmware-specific behaviour stays in that firmware's
extension/add-on, not in the runner or a host tool's name check.
