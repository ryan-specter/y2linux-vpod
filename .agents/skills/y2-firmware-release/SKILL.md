---
name: y2-firmware-release
description: Use when packaging a tested iPod Classic firmware as a single-flavour Iridium/vPod build, publishing it on the developer's own repository as a rom_y2.zip release, and optionally requesting a listing in Innioasis Updater.
metadata:
  version: "1"
---

# Package and release a single-firmware Y2 build

A release is one firmware, one flashable `rom_y2.zip`, and a short page that
tells an owner what it is and what was tested. The build comes from the shared
`ryan-specter/y2linux-vpod` tree; the developer's repository carries only the
release asset, release notes, pinned build recipe and optional site. It does
not fork the runner or host tools.

Finish `y2-ipod-firmware` and any fixes from `y2-iridium-lab` first. Every
shared fix should already be merged upstream or in a PR; build the release from
the upstream commit or release that contains it.

## 1. Prepare the flavour

- Give the firmware a clear label, version and 4:3 splash (320x240 to 480x360).
- Pin every input in `firmware/latest-inputs.json` (version, SHA-256, upstream
  source and backup) and keep the fetched copies under `firmware/.cache/`.
  Prefer the original project's upstream source; verify the SHA-256 before use.
- Check the licence of the firmware and any included assets. Do not include an
  Apple image you are not allowed to redistribute, an owner key, test-network
  credentials or a personal file.
- For an existing Rockbox fork, add its pinned zip to
  `tools/fetch-first-install-inputs` and `CLASSIC_ROCKBOX_INPUTS`, add its
  entry to `CLASSIC_ROCKBOX_FORKS`, `EXPERIENCE_PRESETS` and
  `FIRMWARE_PRESET_SLUGS` as `vpod-<id>`, and update
  `.github/workflows/first-install.yml`. For a Classic 2.0.5-family body, pin
  its body and version marker in the same way.
- The public package carries no owner SSH key (`--no-owner-key`). SSH stays off
  by default; use a separate development build with `--remote` or `--ssh-on`
  only for testing and never publish it as the release asset.

## 2. Build the package

Build the ARM programs and fetch verified inputs first:

```sh
tools/build-poc.sh
tools/fetch-first-install-inputs baseline-324
tools/fetch-classic-firmware
tools/latest-inputs check
```

Build the single-flavour package with the documented preset. The shared base
(RepriseOS, 2.0.5 OS, the Classic firmware partition, Rockbox, PodBox, RockPod,
the extension set and offline own-extensions copy, radio firmware) goes into
every package, whatever the experience; the experience contract only selects
the default boot target and the visible rows:

```sh
python3 firmware/make-flash-package.py \
  --experience vpod-<flavour> \
  --release "$RELEASE_DIR" \
  --radio-firmware "$RADIOFW_DIR" \
  --classic-rockbox "$ROCKBOX_ZIP" \
  --classic-podbox "$PODBOX_ZIP" \
  --classic-rockpod "$ROCKPOD_ZIP" \
  --classic-fw firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
  --label "<Label>" --fw-name "<Name>" \
  --no-owner-key --out firmware/out/<flavour>
```

Add `--classic-reprise`, `--classic-osos`, `--classic-rvx`,
`--classic-version` or a replacement `--classic-rockbox` when the flavour uses
its own files. Every preset needs the reviewed radio firmware; do not publish a
`--no-radio-firmware` development build. The builder writes the folder, zip and
`SHA256SUMS`. CLI flags `--fw-description` and `--updater-icon` exist but
`write_fw_package()` in the same file is not called from `main()` today, so they
do not land in the output; Innioasis Updater CE metadata must be added manually
or by wiring that helper. Keep `--iridium-revision` increasing when rebasing on
a new Y2Linux release.

## 3. Check before publishing

The builder refuses missing inputs and runs its own image, boot and hash checks.
Check the result yourself too:

```sh
cd firmware/out/<flavour>/<package>
sha256sum -c SHA256SUMS
debugfs -R 'cat /usr/share/podium/seed/podium/experience' Y2ROOT.img
debugfs -R 'ls -l /usr/share/podium' Y2ROOT.img | grep owner_key   # must be empty
```

Confirm from the contract:

- `single=<target>` and `systems=<target>` (for example `rockbox:rockpod` or
  `reprise`), `label=<Label>`, `desktop=no`, `reborn=no`, `packages=no`;
- `splash=splash.fb` when a splash was used;
- the intended boot target is the one the firmware has been tested with.

Run the focused host checks:

```sh
python3 firmware/poc/tests/test-experience-presets.py
python3 firmware/poc/tests/test-stage-forks.py
tools/test-all --device off
```

On a Y2, run the hardware checks from `y2-ipod-firmware`: first boot, splash,
wheel, a real song, the firmware's own themes/extensions/add-ons, the Quick
Menu and USB if relevant. Keep proof under `docs/evidence/` with build hashes
and what was not checked. A GUI claim needs the paired real iPod Classic
frame; if it was not run, say so. If no Y2 was available, the release notes
must say **built, not verified on a Y2** and list the first hardware checks.

## 4. Publish on your own repository

Create or use the developer's own public GitHub repository. Keep it thin:

- a tag named for the firmware version (for example `1.0.0`);
- release assets: `rom_y2.zip` (the same full-install zip the builder
  produced), `SHA256SUMS`, and optionally the `*-first-flash.zip` name and
  `updater.png` if useful;
- release notes: what it is, the upstream Iridium/vPod base commit or release,
  what changed, what was tested on a Y2 versus the host, what was not tested,
  and the flash safety warning;
- `README.md`: dependencies, the exact build command, the pinned upstream
  inputs, the licence and attribution, a link to
  `https://github.com/ryan-specter/y2linux-vpod`, and the hardware test steps;
- optional documentation site or mini-site under `docs/` or the repository
  root.

Do not put the runner, host tools, extensions or a copy of the upstream build
tree in the flavour repository. If the firmware needs a shared fix, open a PR
to `ryan-specter/y2linux-vpod` (rule 2c) and release from the upstream commit
that contains it.

## 5. Optional, recommended listing in Innioasis Updater

A release on GitHub works on its own. To make it installable from Innioasis
Updater CE, follow the process documented at
<https://innioasis.app/developers.html>. In short:

1. Make the firmware repository public with a published release that carries
   `rom_y2.zip` (the Y2 full-install package; keep Y1 assets separate).
2. Fork `https://github.com/ryan-specter/updater-ce-neo`, add the Y2 model
   entry (or entries) for the project to `slidia_manifest.xml` with the
   repository, project URL and software name, test the model filters in Updater
   CE, and open a pull request.
3. Follow the site's release checklist and asset naming rules on that page. The
   listing is optional but recommended; it is not live until the manifest pull
   request is merged.

Tell the developer to keep one repository per firmware flavour, keep the
release tag equal to the firmware version, and keep the package file named
`rom_y2.zip`. Link back to the same Innioasis Updater page from the project
README and release notes so owners can find the install path.

## Done

- `rom_y2.zip` and `SHA256SUMS` are built from pinned inputs with the complete
  shared base, the right single-flavour contract, no owner key and no private
  data.
- Host checks pass; Y2 checks and evidence exist, or the release says built but
  not verified with the first hardware steps.
- The public repository contains only the release asset, notes, pinned recipe
  and documentation; shared improvements are upstream in
  `ryan-specter/y2linux-vpod`.
- The Innioasis Updater listing process is linked and followed if the developer
  wants the optional listing.
