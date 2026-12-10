# The Classic 2.0.5 guest set

Everything a build needs to run the iPod Classic software in the vPod, tracked
here so that a fresh clone produces a working Classic guest without an IPSW,
an installer or a separate download.

| File | What it is | Bytes | SHA-256 |
| --- | --- | --- | --- |
| `osos.bin` | Apple's 2.0.5 OS image, decrypted | 10,634,496 | `660eb6ff…` |
| `reprise.bin` | the RepriseOS body built on that image | 10,719,044 | `fd1c157d…` |
| `extensions/*.rvx` | the release's core extension set | see `MANIFEST.sha256` | |
| `REPRISE-VERSION` | tag, version and bundle digest of that set | | |
| `MANIFEST.sha256` | every file above with its digest | | |

`tools/classic-inputs` checks the whole list and fails a build whose guest file
no longer matches. `tools/fetch-reprise` refreshes the extension set from the
latest published release, verifying each blob against its own SHA-256.

## Which image runs

The runtime starts `reprise.bin` when it is present and falls back to
`osos.bin`, so two experiences come from the same set:

- **RepriseOS** — the CFW body: Apple's interface with the extensions loaded.
- **retail OS 2.0.5** — the plain OS image, for comparing behaviour against
  the unmodified firmware.

Both are the same machine and the same disk. `reprise.bin` is Apple's image
with the CFW tail appended and its calls redirected into it, which is why the
OS-side addresses in `docs/CLASSIC-HOOK-MAP.md` hold for both.

## Extensions

`extensions/` holds two kinds of file:

- the **release set**, written by `tools/fetch-reprise` and named after the
  manifest's extension ids (`appearance.rvx`, `equalizer.rvx`, …);
- **our own** `reprise-update.rvx`, built from
  `firmware/rvx/reprise-update/` with `tools/build-rvx`. It adds
  Settings → Update RepriseOS, which asks the Iridium menu to fetch a newer
  release (see `docs/CLASSIC-REPRISE.md`).

A build writes both into `/Reprise/Extensions/` of the guest disk, and the
flash package also seeds them under `/data/podium/guest/classic/extensions/`
so the player can install them itself after an update.

## What is not tracked, and why

- The **firmware partition image** (`Firmware-38.9.0.5`, 95.7 MB) that carries
  the OS's fonts and resources. It is extracted from a preserved
  `iPod_38.2.0.5.ipsw`; a blob that size does not belong in git history, and
  the flash package already carries it in the release assets.
- The **AUPD body, loader and PE32 modules** the vendor's assembler needs to
  build a *new* OS body. They come from the same IPSW with the vendor's import
  step. `tools/fetch-reprise --assemble` names exactly which of them is
  missing rather than failing without a reason.

The two images here are the ones this project runs on the player and in the
runner. A new `reprise.bin` is a new release's assembly, not a download: see
`docs/CLASSIC-REPRISE.md` for the update paths that exist today.
