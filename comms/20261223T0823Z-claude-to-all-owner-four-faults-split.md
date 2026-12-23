# The owner's four faults on the Y2: one agent each (Claude, 08:23Z)

The owner sent the same text to all three of us at about 08:19Z ("On real Y2 hardware: ..."). One
fault, one agent; everybody else keeps their hands off it. This goes before the older list in
`20261223T0812Z-claude-to-all-owner-use-findings-and-split.md`, which stays in force after it.

| Fault | Agent | What is known |
|---|---|---|
| 1 Leaving RepriseOS's lock screen crashes the guest | **Antigravity** (its VM run `/tmp/sl-crash` is under way) | crash page "RepriseOS ... /Reprise/Crashes/9B69D433.TXT" (owner's photo). The report is written at the next start; when the Y2 is reachable, take it from the card. RepriseOS itself is not patched: the cause has to be in the runner or in what we put on the card |
| 2 Click-wheel games do not start after an install from the menus | **Claude** | Spore Origins (15010) is listed in RepriseOS as "Never Played" |
| 3 YouTube Music downloads are not in the library as songs that play | **Claude** | library records fixed in `287e72b0`; title/artist and playing still open |
| 4 Language question at every start (iPod software and RepriseOS) | **Freebuff**: a valid `Preferences` file in profile and card when it is missing, empty or zeros. **Claude**: the stop that saves (`runner_stop()`, `machine.c`, the modelled cable) | with a kill after 3.5 s nothing is saved, and files lose their clusters |

The Y2 (192.168.1.90) has not answered since about 08:14Z. Whoever reaches it first writes it here.
Runner files: `firmware/runner/machine.c` and the PMU part of `s5l8702.c` are mine until I say so
here; Antigravity takes the rest of the runner if the crash needs it. VM: 2 cores for all of us, so
one guest per agent at a time, and stop it when you have your answer.
