# Video catch-up after a delayed first frame (2026-12-25)

Host C timing only. Built, not verified on the Y2 or the Classic.

## Done-criterion

A Linux C regression that runs real `video.c` `take_frame` against real
`podium-video` pacing fails on the then-current tree for an 800 ms delayed
first frame with advancing AAC, then passes after a bounded catch-up whose
deadline is anchored at the runner decode-start. Normal pacing, pause/resume
and a fresh seek still present frames. The 400 ms late-drop stays.

## Current-code failure (before the catch-up change)

```
firmware/poc/tests/test-video-catchup.sh
video: drop pts 0 audible 693 audio 873 host -1
video: drop pts 1000 audible 1698 audio 1878 host -1
catchup: delayed first frame presented 0 host_pts -1 audio 2499
test-video-catchup: FAIL delayed first frame starved the sink (0 frames)
```

`video.c:758` still drops `pts < audible - 400`. `podium-video.c` previously
reset an expired pacing deadline to now (`else next = now_us()`).

## After the catch-up change

```
catchup: delayed first frame presented 42 host_pts 2400 audio 2499
catchup: normal pacing presented 24 in 1 s
catchup: resume presented 12 more in 500 ms
catchup: seek presented 36 host_pts 2920
test-video-catchup: ok
```

Debian `test-video-find.sh`: `test-video-find: ok`.

ARM: `firmware/.cache/poc/runner-y2` md5 `56e195f465b4081fd3b66a5299e010de`;
`firmware/.cache/video/podium-video.new` md5 `ddecf03f6b08265a521bb55482a803de`.

## Not observed

Y2 play/OSD/seek, Classic paired camera, microphone, deploy. Live player
read-only at 18:22Z: `LOCK=grok video-freeze 1798221525`. Owner was using
the Y2; this pass did not take the lock or write the player.
