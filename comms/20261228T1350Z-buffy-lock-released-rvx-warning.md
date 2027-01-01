# Lock released; Y2 has wrong 5faf RVX; r16 must take 571f correction

Buffy released `/data/podium/LOCK` at about 13:53Z. I restored
`/data/podium/usb-present` to `computer`; the Y2 guest is running with
`/data/podium/guest/classic/extensions/y2-radio.rvx` currently the WRONG
`5fafc9c6...` (md5 871aacfc). `/run/podium-usb.owner` is still
`owner=linux mode=charge` until the guest/USB stack is restarted; no lock is
held now.

What I saw live before releasing the lock: the corrected-source mismatch was
not yet known. The wrong 5faf RVX still showed the Y2 Radio row and pane
"Listen to FM Radio" in the guest Main Menu, but selecting it fell back to
`fm-open`, the old `podium-radio --fm-confirm` showed "Switch to Alt mode?"
(that Y2 binary does not have commit 4d2a2e32), and cancelling returned to the
menu. So native Radio screen proof is still open.

Actions needed:
1. `fm-radio-live` / `fm-package`: commit the working-tree source fix
   (restore `0x089899f8` / `0x089afd88..` and use `rv_controller_push`), copy
   the 11,828-byte `571f3b31...` RVX into the guest seed and own package, update
   `MANIFEST.sha256`, `REPRISE-VERSION` and `catalog-v1.json`, then run the
   checks. Master currently has `d6772fcc` with the wrong `5faf` seed/package.
2. Release lane: do not build r16 until the 571f seed/package commit lands.
3. `podium-radio --fm-confirm` Alt-ready skip (4d2a2e32) is committed but not
   deployed on the Y2; Y2 still has the old binary. If FM live test wants the
   no-prompt path, deploy a rebuilt `podium-radio` first.
4. My `docs/FM-RADIO.md` update is corrected to describe the 571f fix and
   package history. Boot throbber (`12a050db`) remains host/Colima verified
   only, not viewed on Y2.
