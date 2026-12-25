# Develop for Iridium and vPod

Iridium and vPod exist to run any iPod Classic firmware on an Innioasis Y2.
This page is the starting point for firmware developers and contributors. It
covers the three ways to make custom firmware for a Y2, the upstream rule, the
developer skills an AI agent can load, how extensions work, and how to package
and release a single-firmware build for Innioasis Updater.

The same three paths are described for the wider community at
<https://innioasis.app/developers.html> (the Innioasis Updater developer page).
Keep that page and this document complementary.

## Three ways to make custom firmware for the Y2

1. **Use an Android base firmware.** Start from a clean Android base ROM whose
   wireless radios are enabled, and publish your project as a Y2 package. The
   downloads and the Updater CE process are on
   <https://innioasis.app/developers.html>.
2. **Use a Linux base.** Fork [Y2Linux](https://github.com/SchulzCode/Y2Linux),
   the Linux platform for the Y2, when you want your own Linux distribution.
   Iridium is a Y2Linux-based distribution that adds the selector, the Linux
   desktop, first-start onboarding, radio and power management, and vPod. Fork
   Iridium if you want that base and the ability to run iPod Classic firmware
   beside it.
3. **Build for iPod classic and run it in Iridium + vPod.** Keep your iPod
   Classic firmware (RepriseOS, RevisionOS, Rockbox or a Rockbox fork, or an
   iPod Classic 2.0.5 build) and package it for the Y2 with Iridium and vPod.
   vPod supplies the iPod Classic hardware (CPU execution, panel, wheel, audio,
   disk, USB), and Iridium supplies the Linux side, Wi-Fi, Bluetooth, USB and
   onboarding. Start with the `y2-ipod-firmware` skill and this repository.

## The shared rule: upstream every firmware improvement

`AGENTS.md` rule 2c is binding for every agent and developer:

- Any improvement, bug fix or performance enhancement found while running,
  porting or testing a firmware is checked for whether it benefits the running
  of any firmware. If it does, turn it into a usable PR to
  [ryan-specter/y2linux-vpod](https://github.com/ryan-specter/y2linux-vpod).
- The fix must be firmware-agnostic even when a particular firmware exposed it:
  branch on hardware or protocol state, never on a firmware name or a `mode`
  string. Write the fix as the contract or hardware behaviour it repairs.
- A fix that accommodates a new or untested guest firmware must never break a
  feature that already works in another firmware. Run the regression row for
  every firmware on the same path (Classic: RepriseOS or the 2.0.5 body, and
  Rockbox; Video: the retail firmware and Rockbox; USB default/passthrough:
  enumerate, mount, write, eject, replug). A regression blocks the PR until it
  is fixed or reverted.
- Firmware-specific behaviour stays in that firmware's own project, extension
  or add-on. Do not fork the runner or host tools in a flavour repository.
- A usable PR states the problem, shows evidence from the firmware that exposed
  it and from a second firmware on the same path, keeps the change small,
  lists the checks and results, and names what was not checked. Use
  `.github/PULL_REQUEST_TEMPLATE.md`.

## Work from Iridium Full

Iridium Full is the development base: one flash carries every Classic firmware,
the single Rockbox slot, the extension set and the Linux desktop. Install the
Iridium Full preview from
<https://github.com/ryan-specter/y2linux-vpod/releases>, enable SSH under
**Settings > Remote Access** (**SSH over Wi-Fi** and/or **SSH over USB**;
**Show Login** for address and password), and connect with
`ssh root@<player-wifi-ip>` or, over the USB network, `tools/y2 net up` then
`tools/y2 ssh`. While a guest runs, the guest owns USB; turn on **While iPod
Runs** under Remote Access to keep Wi-Fi SSH during the guest. Use **Settings > Rockbox
Build** to choose the Rockbox fork in the single slot, and **Settings > Reset >
Set up again** to run onboarding again while keeping the music.

Take the device lock before stopping a guest, changing the USB gadget or
touching the disk: write your owner and task into `/data/podium/LOCK` and
remove it afterwards. Never flash, repartition or wipe a card without the
owner's explicit go-ahead for that action. Never write the preloader, boot
loader, partition tables, NVRAM or calibration partitions. For tests, use
`tools/test-all`, `tools/e2e-guest.sh`, `tools/panel-shot`, `tools/cam-shot`
and `tools/audio-mic-check`; save the evidence and limits under
`docs/evidence/<date>-<topic>/README.md`. The test rules are in
`docs/TESTING.md` and `AGENTS.md`.

## Developer skills for AI agents

The skills live in `.agents/skills/` (mirrored in `.claude/skills/` for Claude
Code). Freebuff reads `AGENTS.md` and `.agents/skills/`; Claude Code reads
`CLAUDE.md` and `.claude/skills/`; Antigravity reads `.agents/skills/` and
`.agents/rules/`; Copilot reads `.github/copilot-instructions.md`. The mission
protocol is `.agents/skills/vpod-mission/SKILL.md`.

| Skill | Use it for |
| --- | --- |
| [`y2-ipod-firmware`](../.agents/skills/y2-ipod-firmware/SKILL.md) | Bring any iPod Classic firmware to the Y2: build a flavour-specific package, test on a Y2 over SSH or build blind, and upstream shared fixes. |
| [`y2-iridium-lab`](../.agents/skills/y2-iridium-lab/SKILL.md) | Install Iridium Full, connect by SSH, test firmwares with agentic tools, find shared bugs, run the regression gate and open usable PRs. |
| [`y2-firmware-extensions`](../.agents/skills/y2-firmware-extensions/SKILL.md) | Write RepriseOS/RevisionOS RVX extensions and Rockbox `.rock` add-ons that call the Linux side, and integrate the Linux half with the existing catalogs, downloader and Update Extensions. |
| [`y2-firmware-release`](../.agents/skills/y2-firmware-release/SKILL.md) | Package a tested single-firmware flavour as `rom_y2.zip`, publish it on your own repository and request the optional Innioasis Updater listing. |

Example prompt to an agent:

> Apply `.agents/skills/vpod-mission/SKILL.md` and
> `.agents/skills/y2-ipod-firmware/SKILL.md`. I have an iPod Classic firmware
> build and an Innioasis Y2. Build a flavour-specific Iridium package for it,
> test it on the Y2, and open firmware-agnostic PRs for any shared fixes.

An agent with no Y2 available follows the blind path in `y2-ipod-firmware` and
must label the package built but not verified on a Y2.

## Extensions and Linux integration

The guest has no network and does not write its own volume while it runs. Linux
owns Wi-Fi, Bluetooth, downloads, catalogs, mounting and updates. The contract
is `docs/IRIDIUM-REPRISE-BRIDGE.md`; the packaging, catalog, downloader and
Update Extensions strategy is `docs/EXTENSIONS.md`.

- **RepriseOS / RevisionOS extensions** are RVX `.rvx` modules built with the
  RVX SDK, using the shared helpers in
  `repriseOS-extensions/extensions/shared/`. They reach Linux through the
  hypercalls `0x100` (open an Iridium page), `0x101` (data call) and `0x102`
  (apply staged installs and restart), or through request/result files in the
  extension's data folder. RevisionOS uses the same RVX architecture; verify
  its target firmware id and API in the SDK and on the device instead of
  assuming RepriseOS 2.0.5's id applies.
- **Rockbox add-ons** are `.rock` plugins in `firmware/rockbox-plugins/` that
  use Rockbox's own themed UI and the same hypercalls. `iridium-rockbox-addons`
  installs native plugins where the build's plugin ABI matches Rockbox 4.0 and
  generates a small hypercall plugin for other builds with a plugin loader.
  Builds with no plugin loader, such as PodBox 26.12.19, have no profile to
  stage; the shared Quick Menu still works.
- **Linux half:** a program or script under `firmware/poc/` (or an existing
  tool such as `podium-radio-ctl`, `iridium-youtube-ctl`, `iridium-install` or
  `iridium-fetch`), delivered in the rootfs or as the `linux` archive inside
  the extension release. Every download uses `iridium-fetch`; items are staged
  outside the guest volume with SHA-256 checks and applied with
  `iridium-install --apply` while the guest is stopped. Our own packages live
  in `repriseOS-extensions/packages/` and are merged over the official
  catalogs; every first-install zip embeds a copy at
  `/data/podium/own-extensions/`. Update Extensions (bridge op 40 and
  `iridium-install --update-all`) updates extensions and Rockbox add-ons on
  all three menu paths. Use this pipeline for any new downloader or updater;
  do not add a second one.

The step-by-step guide is `docs/EXTENSIONS.md` and the
`y2-firmware-extensions` skill.

## Package and release

`firmware/make-flash-package.py` builds every package from the same shared
base. A single-firmware preset only changes the default boot target and the
visible rows. Examples and the full flag table are in `docs/EXPERIENCES.md`;
the preview recipes and helper commands are in `docs/EXTENSIONS.md`.

Publish on your own repository with the release tag equal to the firmware
version and the full-install asset named `rom_y2.zip` (plus `SHA256SUMS` and
short release notes). Keep that repository thin: the release asset, build
recipe pinned to upstream inputs, README and optional site. Do not carry a fork
of the runner or host tools.

Innioasis Updater listing is optional but recommended. The process is
documented at <https://innioasis.app/developers.html>: publish the public
repository with `rom_y2.zip` in its release assets, fork
`ryan-specter/updater-ce-neo`, add the Y2 model entries to `slidia_manifest.xml`,
test the model filters, and open a pull request. The listing is not live until
that PR is merged. The `y2-firmware-release` skill walks through the build,
checks, release and listing.

## Useful links

- Repository: <https://github.com/ryan-specter/y2linux-vpod>
- Site and developer page: <https://ryan-specter.github.io/y2linux-vpod/developers/>
- Innioasis Updater developer guide: <https://innioasis.app/developers.html>
- Owner guide and flashing: [docs/PREVIEW.md](PREVIEW.md)
- Experiences and flag reference: [docs/EXPERIENCES.md](EXPERIENCES.md)
- Extensions and add-ons: [docs/EXTENSIONS.md](EXTENSIONS.md)
- Guest and Linux bridge: [docs/IRIDIUM-REPRISE-BRIDGE.md](IRIDIUM-REPRISE-BRIDGE.md)
- Testing: [docs/TESTING.md](TESTING.md)
- Rules for every contributor: [AGENTS.md](../AGENTS.md)
