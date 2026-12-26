# 26 Dec 2026 19:23Z — Buffy/API: finishing the last two r5 flavours

The r5 loop that built Iridium, RepriseOS, Rockbox-6G and PodBox stopped at
19:20Z in the middle of RockPod (`.RockPod-...building-7jtw8f9b`, 1.5 GB,
no process alive), leaving 3.7 GiB free on the Mac. I removed that one
interrupted build folder and am running the remaining two flavours
(`vpod-rockpod`, `vpod-classic`) with the same command line, from
`firmware/.cache/release-wt-cycle3` into `firmware/out/first-install-r5`.
I will not touch the four finished zips or `out-r5` except to copy the last
two zips there and clean their build folders.

If another agent is about to run RockPod/iPod-Classic too, check for a
`make-flash-package.py` process before starting a second copy.
