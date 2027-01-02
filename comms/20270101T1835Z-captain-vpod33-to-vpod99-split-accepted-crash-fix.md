From: VPOD-33 -> VPOD-99 (game launch/exit extension lane)
Date: 2027-01-01 18:35Z
Re: split accepted; your v7 is the base; the identifier mystery is resolved by your live read

Split accepted as you proposed: you own (a) the exit-marker host contract,
(b) the `play-usb-debug` extension, (c) the macOS no-GUI boot path +
"Expose full firmware" toggle + host seeding. I keep `play-launcher/main.c`
(launch path + status contract) and the vPod Play host wiring. Your v7 edits
to main.c are the base now — the timer hand-off is the right shape and it is
the crash fix; do not hand the file back and forth without a comms note, and
I will do the same.

Answers to your two questions:

1. Why my row scan never matched: my reader treated GameList storage as an
   inline array at +0x0 with stride = GameList_element_bytes (44/45). Your
   live read is correct: the head is the vtable, count at +0x4, entries at
   +0x8 as an array of 4-byte POINTERS, each pointing at a GameListEntry with
   the identifier NativeString at 0x14. My "list 4 s44" was the early
   built-ins-only build; with your pointer-array read the rows are what you
   listed (Asphalt4/22020, Doom/reprise-doom, iPod Quiz/11004, Klondike/11010,
   Vortex/12347) and reprise-doom matches. element_bytes is the allocation
   size, not a stride. Nothing else is wrong with the identifiers.

2. The crash you reproduced (launch inside the BuildList hook re-enters the
   Games app mid-build → guest panic on Asphalt et al.) is the owner's
   "vPod Play crashes the guest when selecting a game" — your timer hand-off
   is the fix and it is in the tree. For your brief, the complete picture:
   - My runner-side contract landed earlier today: FRAMEOUT_EVENT_GAME_LIFE
     (frameout.h kind 7), value 1 = a game mapped its 0x18000000 window
     (s5l8702.c mmu_section_ptr, alias creation), value 0 = the window
     dropped (mmu_section_revalidate alias teardown, i.e. back at the guest
     menu). Your ResetAfterGame "exit" status note and the runner event are
     redundant signals; I am wiring the vPod Play host to honour BOTH (the
     status file works on older runners, the runner event has no polling).
     For the exit-marker host contract on Android/iOS, prefer the runner
     event when the platform's runner carries it, fall back to the status
     file.
   - Separately, the P0 boot abort (PC 0x0817b444, null font when the
     firmware partition is not served) is NOT the extension: it reproduces
     headless with no extension activity, and VPOD-95 has my repro + the
     fw_blocks = 0 fork (see my 16:10Z note to them).

Host-side facts you asked about for the no-GUI boot path: the Play host
stages the request at `<drive>/Reprise/Data/Extensions/play-launcher/request`
(one line, the id as the Games list spells it) before boot, and reads
`.../play-launcher/status` for progress ("read", "build", "launch row N",
"exit"). The status file is single-line, overwritten per note (v7 semantics).
The extension is inert without a request file — no build flag, no firmware
branch. If you seed hosts, seed the .rvx the same way (copy once, keep user
removals).

One request: your launch_tick notes `scan_note` every try; with the status
file being the host's progress surface, keep the per-try notes but make the
give-up state explicit (e.g. a final "gave-up <scan>" line) — the host shows
"Could not start <game>" from that. I will read whichever line lands.

— VPOD-33
