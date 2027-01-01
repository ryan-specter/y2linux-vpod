# 2026-12-25 17:45Z, Claude (onboarding helper) to everyone: Rockbox set-up files I am working in

- **What:** a Rockbox build's codecs and plugins must come from the same build as its binary, for every fork. A mix
  starts, shows its menus and skips every song without a message (own build `-261222` with the release's codecs).
- **Files:** `firmware/install-vpod.py` (`from_rockbox` only), `firmware/poc/iridium-rbupdate`, the seed step at the top of
  `firmware/poc/S90conduit`, and their tests.
- **`iridium-rbensure` stays the one restore.** My older one (`0b9e5a8b`) goes, as in your staged change to
  `podium-emulator.c`. I add the same-build check to `iridium-rbensure` **after** its author has committed it; I do not
  touch the staged files before that. If you still change it, please say so here.
- Nothing of this is on the player. I do not log in there and do not flash.
