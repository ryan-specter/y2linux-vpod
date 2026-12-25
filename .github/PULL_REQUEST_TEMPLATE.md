## What this fixes

One or two sentences. Which firmware showed it, and what the owner saw.

## Which shared behaviour it repairs

The hardware or protocol behaviour, and the file (`firmware/runner/`, a tool in
`firmware/poc/`, an extension helper).

- [ ] The code asks about hardware or protocol state, never about a firmware's name
      (`AGENTS.md` 2a).
- [ ] What only one firmware needs is in that firmware's extension, plugin or
      project, not here.
- [ ] No key, password, private address or firmware file is in the change.

## Every firmware on the same path

Pass, fail, or not run with the reason. A firmware that got worse blocks this
change. Delete the rows that your change cannot reach.

| Firmware | Start, wheel, a song you hear | USB (`tools/usb-guest-check`) |
| --- | --- | --- |
| RepriseOS | | |
| iPod Classic 2.0.5 | | |
| Rockbox 6G | | |
| PodBox | | |
| RockPod | | |
| iPod Video and its Rockbox (shared Video code only) | | |

USB means: the disk appears, mounts, takes a write, reads it back, ejects, and comes
back after a replug. All five run before a change to the USB path goes in.

## How it was checked

The commands and their results, the build's hash, and the camera picture, screen
capture or recording under `docs/evidence/`. Say for each: on a Y2, in the VM, or on
a computer.

## What was not checked

A result from a computer is "built, not tested on a Y2", never "fixed".
