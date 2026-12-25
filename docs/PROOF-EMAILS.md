# Proof emails

Every agent sends proof to the owner, with the proof attached. This file is the
command sheet and the gate list. The rule itself is in `AGENTS.md`,
`docs/AUTONOMY.md`, `.agents/skills/vpod-mission/SKILL.md` and
`docs/plan/08-agent-protocol.md`.

## Why a sender of our own

The connected mail tool sends text but can attach only a file already in its
own store. Mail.app has no account on this Mac. So `tools/proof-mail` builds the
MIME message and sends it over Gmail SMTP. It writes `proof.eml` and
`proof.txt` into the evidence folder before it tries to send, so an email that
did not go out is still a file the owner can open.

## One-time setup (the owner)

Gmail needs 2-Step Verification on. Create an app password, then store it
without echoing it. ADDRESS is the one in `OWNER`, near the top of `tools/proof-mail`:

```sh
read -s -p 'Gmail app password: ' P &&
  security add-generic-password -a ADDRESS -s vpod-proof-mail -w "$P" &&
  unset P
```

`tools/proof-mail` reads `$VPOD_PROOF_MAIL_PASS`, then
`$VPOD_PROOF_MAIL_PASSFILE`, then that keychain item. It never prints the
password and never writes it into the evidence folder.

## The command

```sh
tools/proof-mail --area fm \
  --claim "the guest's Radio menu opens and plays 98.5 MHz" \
  --evidence docs/evidence/2026-12-15-fm-radio \
  --attach docs/evidence/2026-12-15-fm-radio/radio.png \
  --attach docs/evidence/2026-12-15-fm-radio/station.m4a \
  --build runner-y2=06ac841d \
  --command "tools/y2-lab shot /tmp/radio.png" \
  --observed "Radio row present; 98.5 MHz audible" \
  --not-observed "RDS text" \
  --next "email the FM gate to the owner"
```

It refuses a message with no attachment, a missing or empty file, no evidence
folder, no `Next:` line, or more than 15 MiB in total. Subject:
`[vPod] <area>: <claim> - <date>` (ASCII hyphen, so every client shows it and
the test can assert it). Exit 0 = sent, 2 = refused, 3 = not sent.

`--dry-run` writes the message and needs no credential:

```sh
tools/proof-mail ... --dry-run
```

## What counts as proof

| Area | The proof that must be attached | Not proof |
| --- | --- | --- |
| Time in Iridium Linux | `date -u` on the player and on this Mac, and a frame of Iridium's clock page | a log line |
| Time in the guest | the guest's own clock or Date & Time screen in one frame, beside the Linux time | the runner's clock |
| Clickwheel games | a video of play driven through the wheel, plus one frame of the game | a menu frame |
| Music playback | the Now Playing frame with the position past 0:20, plus a mic recording at low volume | an ALSA byte rate |
| FM radio | the guest's Radio screen, the frequency change, the `dock: the FM remote is attached` line and the `URXH` read count, plus a mic recording of the station | the dock log alone |

A capture nobody looked at is not proof. Open the frame, listen to the
recording, and put the numbers in the body.

## Gates

Each gate ends in one email. "Status" is what was measured, not what is hoped.

| Gate | Claim to prove | Status 2026-12-14 |
| --- | --- | --- |
| E0 | the rule and the sender work | built and host-tested; the first email is this gate |
| E1 | Iridium Linux has correct network time | not verified; measure `timedatectl` and `date -u` against this Mac first |
| E2 | the guest shows the same time | not verified; the guest reads the PMU clock registers, the runner's model is the suspect |
| E3 | clickwheel games run | partly: Tetris and Asphalt ran on 2026-12-12; no wheel-driven video yet |
| E4 | music is audible | not verified: the decode bridge is not deployed and the owner hears nothing |
| E5 | the stock Radio menu plays FM | blocked: the dock identifies and the guest never reads `URXH` (2026-12-14) |

## When it cannot send

`not sent:` names the missing credential or the network error. Then:

- keep the `proof.eml` in the evidence folder and name its path in the journal;
- say "not emailed" in the reply and in the handoff log;
- never write that an email was sent.
