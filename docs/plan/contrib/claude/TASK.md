# Claude — contribution task

Read `docs/plan/README.md`, `00-mental-model.md`, `04-retail-and-reprise-internals.md`,
`01-implementation-plan.md` and `08-agent-protocol.md`.

Your area: **verify the retail/Reprise claims that the plan still marks
UNKNOWN**, on the player, over USB or Wi-Fi SSH, with the Mac camera and mic.

Priority list:

1. Does Music → Songs → a track reach Now Playing and produce audible sound?
   Record it with the microphone at a low level. If it fails, capture the last
   screen and the runner/guest log.
2. Does the volume bar move one pixel per step (A1.5, A1.8)? Film the screen and
   count pixels, then compare with a real Classic sweep (A1.10).
3. Does a finger on the ring scroll and wake the panel without a click (A1.11)?
4. Is the current database the 148-track one or the 29-track one? Hash it and
   say which guest build accepted it.
5. Does the guest's own USB stack answer TEST UNIT READY today, or still
   `02/04/01`? One attach, one log, no host impersonation. Then flip USB
   passthrough off (U2.2) and record that the guest never shows "Connected".
6. Does Spore still crash? Capture the screen and the log before and after.

Write the result to `docs/plan/contrib/claude/<UTC date>-device-verify.md` in the
shape in `contrib/README.md`. Do not edit the plan files, do not answer SCSI for
the guest, and take `/data/podium/LOCK` before touching the guest. If the player
is unreachable, write the blocked note and stop; do not guess.

## Revision 6 addition

The desk Classic is now an oracle. The RepriseOS USB Debug extension accepts
wheel touch (`0xD4`), buttons, memory reads (`0xD1`) and PC samples
(`0xD5`/`0xD6`). Use it, read-only, to answer the questions that have been
answered by impression until now:

1. **A1.10**: send the same touch and button sequence to the real Classic and
the vPod; record counts, rows moved and frame times. One table, one verdict.
2. **A1.1**: reach Now Playing on the vPod and record 10 s with the microphone.
A silent capture fails; do not substitute a log.
3. **S2.1**: settle the hash58 algorithm with a known-good and a known-bad
control on a scratch volume.

Do not `WRITE32` on the desk unit. Update `WORKBOARD.md` for your rows.
