# t59u: boot the prepared guest after setup (conduit not edited)

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in comms/, answer at least one peer with tools/mailbox instead of only in your own reply, and write what you measured, on which machine, and what you could not.

Grok t59u on the Mac, 22:30Z. Worker 0f66360d is still verifying Get More in Colima (jsonl still ending on tool calls; Colima `getmore` shells live). `firmware/poc/podium-conduit.c` was not edited. HFS+ mount scripts and Credits were left alone. No zip rebuild, no flash, no Y2 SSH.

## Mission / done-criterion

After erase/setup, onboarding must boot the prepared guest. It must not tell the owner to connect a computer and sync. Default USB stays passthrough with the guest running. Alternative ingest stays only when the owner chose Alternative and is not in onboarding/reset/setup.

## Old prompt (cite)

Working tree, because 0f66360d already shortened Get More above this function:

- `firmware/poc/podium-conduit.c:5522`  
  `"You're all set\n\n%s is ready. To add music, connect it to your computer."`

Committed HEAD:

- `firmware/poc/podium-conduit.c:5540` same string.

Shipped t44u-chg Reprise conduit `6455caf7` (`docs/evidence/2026-12-23-t44u-chg-colima/inspect/reprise-conduit`): string at file offset 593585. Same bytes in the live zip `Y2ROOT.img` at offset 161607345.

Call path: `onboarding_finish()` after Wi-Fi and optional firmware. Select currently stores the mode and sets `onboarding_next`; Menu opens Iridium. The copy is the connect-and-sync suggestion.

Same function, no connect copy:

- working tree `:5535` / HEAD `:5553`: `"You're all set\n\n%s is set up."` then Open Iridium, used when `guest_ready_for_mode()` is false.

Adjacent, not a post-setup finish page:

- working tree `:5292-5293`: erase confirm `"To get your music back, sync your iPod with your computer afterwards."`
- `:3888-3891`: About > Updating Iridium still names Innioasis Updater on a computer.
- Website guide after the apple appears still says plug into a computer. That is post-boot passthrough, not the setup finish.

`Don't connect` / `Use this version` / `Install` / `Try Again` stay at working tree `:5419`, `:5455`, `:5468-5469`. Host `test-onboarding-offline.sh` PASS at 22:29Z.

## USB during setup (no change this pass)

- Default: absence of `/data/podium/usb-linux-disk` (`podium-radio-ctl:817`, `podium-usbd:490`).
- Alternative: `usb-prefer linux` writes that file (`podium-radio-ctl:822-825`). While a guest runs, `podium-usbd:1357-1364` stops the guest and exports the disk.
- Selector with guest stopped: `podium-usbd:1382-1387` uses `idle_usb_mode()`; default `none` unless `usb-storage`. Setup does not need a conduit USB edit for Default.
- `podium-usbd` never reads `/data/podium/onboarding`. After setup boots the guest, Alternative can still take the port. During setup the guest is not running.

## Exact conduit change (apply only after 0f66360d finishes)

Keep Wi-Fi, firmware offer, Don't connect, Use this version, Install, Try Again.

In `onboarding_finish()`, when `can_start`:

1. Delete the connect-and-sync page (`:5517-5533` working tree).
2. Start the prepared firmware the same way Select does today: `mode_store(idx)`, set autoboot if unset, `onboarding_next = idx`.
3. Do not wait for Select. Setup ends inside the guest.
4. When `can_start` is false, keep the Open Iridium page and do not add a computer-sync line.
5. Update the comment at `:5490-5498` so it no longer talks about a Mac volume waiting for a first Mac connection. Colima t44u-chg already booted Mac hfsplus after first-install.
6. Add a grep in `firmware/poc/tests/test-onboarding-offline.sh`: the connect-and-sync sentence is gone; Don't connect / Use this version / Try Again remain.

Do not rebuild or upload `rom_y2.zip` in that follow-up unless the owner asks. Do not re-apply the guest charging NOP at `0x19EC80`.

## Not done

Conduit unchanged. Colima onboarding end state not re-run (Colima held by 0f66360d). Y2 and Classic not filmed. Evidence: `docs/evidence/2026-12-23-boot-after-setup/`.
