# Known issues reported by the owner, 26 December 2026

Owner report, given in the chat on 2026-12-26 while the Y2 was in their hands.
Except where a note says otherwise, no fix has been verified on the player yet.

## Video playback in RepriseOS is poor

The owner reports that video playback in RepriseOS is still poor. Treat it as
not working until a longer clip plays to the end without turning green or
going black. The earlier observation is in
`docs/evidence/2026-12-24-video-swarm/repriseos-y2/README.md`.

## Games cause glitchy audio playback

Games leave audio playback glitchy or as static. No microphone check on the
player has passed since the report, so treat the glitch as still present.

## YouTube Music library load wipes album artwork

When YouTube Music loads the media library again, the album artwork can
disappear. Two code fixes are in the tree and pass the host test
(`firmware/poc/tests/test-library-covers.sh`): commit `3189b345` keeps the
picture links of a library update that ends early, and a 26 December change
compares file times in nanoseconds so a song replaced in the same second as
`iTunesDB` gets its new cover instead of the old one. Neither is verified on
the Y2 yet; treat the owner's cover loss as still open.
