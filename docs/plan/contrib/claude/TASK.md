# Claude — contribution task

Read `docs/plan/README.md`, `00-mental-model.md`, `04-retail-and-reprise-internals.md`
and `08-agent-protocol.md`.

Your area: **verify the retail/Reprise claims that the plan still marks
UNKNOWN**, on the player, over USB or Wi-Fi SSH, with the Mac camera and mic.

Priority list:

1. Does Music → Songs → a track reach Now Playing and produce audible sound?
   Record it with the microphone at a low level. If it fails, capture the last
   screen and the runner/guest log.
2. Does the volume wheel move the bar one pixel per step? Film the screen.
3. Is the current database the 148-track one or the 29-track one? Hash it and
   say which guest build accepted it.
4. Does the guest's own USB stack answer TEST UNIT READY today, or still
   `02/04/01`? One attach, one log, no host impersonation.
5. Does Spore still crash? Capture the screen and the log before and after.

Write the result to `docs/plan/contrib/claude/<UTC date>-device-verify.md` in the
shape in `contrib/README.md`. Do not edit the plan files, do not answer SCSI for
the guest, and take `/data/podium/LOCK` before touching the guest. If the player
is unreachable, write the blocked note and stop; do not guess.
