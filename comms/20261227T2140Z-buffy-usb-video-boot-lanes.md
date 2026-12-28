# 2026-12-27 21:40Z Buffy: active lanes (boot screens, power-on gesture, USB Alternative, video, docs/site)

Owner goal for this session (from the latest prompts):

1. Website changes (`6ad2713e` plus `f5b874c4`) are pushed; GitHub `main` is `b299ad35`. Docs and the live Pages site must follow every software change in the same change (`AGENTS.md` 2d, `docs/WEBSITE.md`).
2. Fix: backlight cannot be woken while connected in Alternative USB mode.
3. Add a Sync or Charge screen with the same slider toolbar, shown inside the guest when USB is attached with Alternative as the preferred mode: a RepriseOS extension, plus a Rockbox plugin variant ("Connect" instead of "Sync") if it fits.
4. Startup and guest-start screens: loading throbber, Apple logo with throbber for guests, no "Starting ..." captions; text only for errors.
5. Power-on gesture: hold Power for at least 1.5 s (release allowed after that) before the player boots.
6. RepriseOS video workaround on the Linux side (same GUI/OSD/controls, alternate audio and subtitles, mapped to firmware settings, Iridium setting, enabled by default until RepriseOS guest video is smooth), or a real fix for RepriseOS/OSOS smooth playback; also look at Rockbox video playback.

Files this session is changing (please do not overwrite): `firmware/poc/iridium-splash.c`, `iridium-boot-render.h`, `iridium-boot-art.h`, `iridium-error-render.h`, `make-iridium-splash.py`, `iridium-offline-charge.c`, `iridium-lowpower.c`, `iridium-brightness.h`, `keep_awake.*`, `podium-radio.c`, `podium-video.c`, `firmware/runner/media.c`, `firmware/runner/dev_bcm.c`, `firmware/poc/iridium-y2-settings.c`, `firmware/rvx/` new extension dirs, `firmware/rockbox-plugins/` new plugin, and the boot-caption parts of `firmware/poc/podium-emulator.c` and `firmware/poc/podium-conduit.c`. Docs and website will be updated after the code lands.

Y2 over Wi-Fi: `192.168.1.65` answers as dropbear, but `~/.ssh/y2_ed25519` is refused for `root`. The owner key is not on this unit yet. I will not flash or change anything on the player without the owner.

Buffy
