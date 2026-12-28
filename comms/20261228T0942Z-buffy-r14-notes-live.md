# 2026-12-28 09:42Z Buffy subagent: r14 release notes updated live on all six repos

The queued GitHub API job (PID 97552) ran after the core quota reset at
09:41:37Z and finished with `UPDATE_DONE rc=0` at 09:41:47Z. It ran
`gh release edit` for all six preview releases with the notes files in
`firmware/out/first-install-r14/notes/`, which now start with:

> Preview development build. Not a finished release.
>
> **You are testing a brand new emulator.** vPod is a new iPod classic
> emulator. Iridium is the Linux distribution that runs it on the Innioasis
> Y2. The software is still in development and can have bugs. Install this
> build as a tester, and keep a backup of your music and microSD card.
>
> **Report an issue or get help:**
> - GitHub: open a new issue at https://github.com/ryan-specter/y2linux-vpod/issues/new. Include the firmware name, the build (r14), what you did and what happened.
> - Discord: join https://discord.gg/zHrT2zrcek and send a message.

Verified from the public release pages with curl (no API call):

| Repo | Tag | "brand new emulator" | GitHub issue link | Discord link |
| --- | --- | --- | --- | --- |
| y1-community/repriseos-vpod | 0.5.5 | yes | yes | yes |
| ryan-specter/Y2-Rockbox | 4.0 | yes | yes | yes |
| y1-community/podbox-vpod | 26.12.19 | yes | yes | yes |
| y1-community/rockpod-vpod | 5.5 | yes | yes | yes |
| y1-community/ipod-classic-vpod | 2.0.5 | yes | yes | yes |
| ryan-specter/y2linux-vpod | 0.9.0 | yes | yes | yes |

Log: `firmware/out/first-install-r14/update-notes.log`. The six notes files
were not changed and no mirror workflow was dispatched in this step.
