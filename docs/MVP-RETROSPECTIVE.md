# Preview Release MVP retrospective (2026-12-24)

Requested work compared with what is achieved and evidenced. A bench pass is
not hardware proof.

**Newer than this page (26 December 2026):** jumping inside a film is not confirmed
on the Y2, in any firmware. In RepriseOS a film stutters, and jumping goes wrong;
Rockbox plays films smoothly on the Y2. The rows below are what one 30-second clip
did on 24 December. The current state is on the
[progress page](https://ryan-specter.github.io/y2linux-vpod/progress/), and the owner's
reports are in [the evidence note](evidence/2026-12-26-owner-reports/README.md).

## Requested vs achieved

| Requested | Status on 2026-12-24 |
| --- | --- |
| Working RepriseOS and Rockbox video playback | **RepriseOS:** a 30-second clip played on the Y2 with the rebuilt runner, with pause, replay and one jump with the scrubber; audio-clock sync fixes are in `firmware/runner/video.c` (evidence: `docs/evidence/2026-12-24-video-swarm/repriseos-y2/README.md`). **Rockbox:** stock Rockbox 4.0 MPEG-1 playback and held Previous/Next seek pass on the Colima USB rig; Y2 playback was not measured that day (evidence: `docs/evidence/2026-12-24-video-swarm/rockbox-video/README.md`). |
| Scrubbing/seeking on RepriseOS | **Seen once, not confirmed in daily use.** Center opened the scrubber, the wheel moved the playhead to 0:00 / -0:30, and Center committed a seek: the helper restarted at 5,068 ms and decoded the remaining 749 frames (evidence: `docs/evidence/2026-12-24-video-swarm/repriseos-y2/runner-video-seek.log`). **Gap:** holding Next/Previous left a green undecoded plane; that gesture still needs a fix. Rockbox held Previous/Next seek is verified on the rig only. |
| USB passthrough on the Y2 | **Confirmed working** on 24 December. With disk use disabled again in the menus, the iPod is no longer blocked by the Connecting/Synchronizing screen on the Y2. |
| Solar button glyphs on the site and in-device UI | Site glyph masks and in-device RepriseOS extension / Iridium screens are implemented and rebuilt; visual sizing check should be done. |
| Iridium Full as power-user desktop firmware | Site copy de-emphasises Iridium Full as the power-user desktop package and steers daily users to RepriseOS or Rockbox. The Iridium Full first-install zip is again the full selector: it stages RepriseOS, Rockbox 6G, PodBox, RockPod, iPod Classic and the Linux desktop, and its Rockbox builds start from the selector. |
| Accurate Innioasis Updater CE wording | Site and mini-sites now state RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE; PodBox, RockPod, iPod classic and Iridium Full preview builds are linked on GitHub, with more to land in Updater CE later. |
| Smaller, legible site type | `html { font-size: 80%; }` and mini-site scale changes are in `www/shared/poster.css`; visual check still recommended. |
| Dark mode on light sections | Dark-mode CSS added for white/light sections while poster-coloured sections keep their colours; visual check still recommended. |
| “Getting started” rename | Guide page and navigation renamed with added onboarding screenshots. |

## Preview Release MVP status

- **USB passthrough and syncing meet the MVP bar.** USB passthrough is
  confirmed working on the Y2, and with disk use disabled again in the menus
  the iPod is no longer blocked by the Connecting/Synchronizing screen. They
  should be stabilised and regression-tested, not put at risk with new changes.
- **Core preview value is met:** selectable iPod Classic firmwares on the Y2,
  available install path in Innioasis Updater CE for RepriseOS and Rockbox,
  linked preview builds for the other flavours, and honest status reporting.
- **Video:** one 30-second clip played in RepriseOS on the Y2, with pause,
  replay and one jump; longer films stutter and jumping goes wrong there. Rockbox
  playback and held Previous/Next seek passed on the Colima rig. Held Previous/Next
  recovery on RepriseOS (green plane) remains a follow-up.
- **Before calling video complete:** fix held Previous/Next recovery on the
  Y2, and visually check glyph sizing and dark mode once more.

See also the site progress and developer pages.
