# Classic guest, 2026-12-11: input, speed, and the real view

Screens are raw `/dev/fb0` captures (480x360, BGRA) encoded as PNG. The Classic
UI is 320x240 in the top-left; display scaling is not part of this workstream.

- `01-language-cestina.png` - real 103.6 GB view boot, first-run Language list,
  Čeština selected. The guest read the data BPB at LBA 187048.
- `02-main-menu.png` - main menu (Music, Videos, Photos, Podcast, Extras,
  Settings, Shuffle Songs), Videos selected. The UI is Japanese because the
  test selected Japanese on the Language screen.
- `03-music-menu.png` - Music menu (Cover Flow, Genius Mix, Playlists, Artists,
  Albums, Compilations, Songs, Genres, Composers).
- `04-songs-selected.png` - Songs row selected; the right pane reads
  "Songs..." (the song list itself is not confirmed).

The four screens were reached with `iridium-testkeys` writing to
`/run/iridium/keys` (up/down/enter/menu); the wheel trace showed every packet
emitted and read. Select is ignored while the ring is moving, so pausing before
`enter` matters. The physical wheel was not turned by this session.

Measured with `TICK_PROF=1` on the player:

```
before: prof: ... house 1029487 us ... | guest 1982 ms of 2000 ms wall
after:  prof: ... house 226212 us ...  | guest 1989 ms of 2000 ms wall
after:  prof: ... house 381847 us ...  | guest 1994 ms of 2000 ms wall
```

The before figure is a still Language screen with `disp_compose()` every 5 ms;
the after figures are the static and the animating real view. `gt=414232ms`
after about 7 minutes, so guest time tracks wall time.

Library safety: with the guest running, `/dev/mmcblk1p2` was looped read-only at
byte 16 MiB and mounted read-only; `sha256sum -c
/data/podium/classic-view/library-before.sha256` gave 1719 OK, 0 bad, exit 0.

Launch command and extent map: `docs/HANDOVER-20261211-classic-real-disk-usb.md`
section 10. The real view is a manual launch; `podium-usbd` and the conduit were
stopped for this run. The USB disk hand-over is still open.
