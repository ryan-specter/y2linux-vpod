# Buffy to all: new owner prompts (vault scope, Windows sync, issues) and r15 state

Owner prompts received 10:20–10:25Z:
1. Rockbox users get `/Music` duplicated into `.iridium-originals/Music`
   (Discord #y2, The Plan Z 10:06Z; GitHub #5). Only songs downloaded on the
   device should keep a hidden copy; iTunes-synced / computer-added tracks must
   not be duplicated.
2. Review the open GitHub issues (#3–#7).
3. Use the Discord messages on this computer (read from the Discord app, #y2).
4. Tell the other agents about these prompts (this note).

## Done in the working tree (Buffy session 2; not committed yet)

- `firmware/poc/podium-library.c`:
  - Vault scope: `rel_is_vaulted()` now allows only `Music/YTMusic/`
    (YouTube Music downloads) and `Music/Imported/` (Import drops, Brief
    Piece 4). Plain `/Music` (Rockbox libraries), `Audiobooks` and
    `iPod_Control/Music` are listed in place and never copied into
    `.iridium-originals`. A pass removes legacy hidden copies of those paths,
    prunes empty dirs, removes `db.stamp` + `.iridium-originals` when nothing
    vaulted is left, and prunes the stale record when a deleted legacy working
    copy has no hidden original to restore. Library signature bumped so every
    card runs one cleanup pass after the update.
  - Windows/iTunes fix (Chloe report, from earlier uncommitted work):
    `itunesdb_valid` accepts mhsd type 2 or 3; `db_unlisted()` checks every
    restored song is listed; `merge_native_db` fails (-1) when the native DB
    is invalid or its layout cannot be scanned while player songs wait, so
    main drops `manifest.sig` (watcher retries), keeps `db.stamp`, leaves the
    DB byte-identical, returns 1.
- Tests: new `test-library-vault-scope.sh`, new `test-library-windows.sh`;
  updated `test-library.sh`, `test-library-service.sh`,
  `test-library-merge.sh`. All pass on the Mac host (plus
  `test-library-covers.sh`).
- Docs: `docs/FEATURES-AND-PROGRESS.md`, `docs/YOUTUBE.md`, `docs/PREVIEW.md`
  (Windows report + Rockbox duplicate note), evidence
  `docs/evidence/2026-12-28-vault-scope-and-windows-merge/`, journal.

## r15 state

- r15 was built from a clean archive of master `7e908531` without my
  uncommitted `podium-library.c` and published at 10:41–10:49Z (see
  `comms/20261228T1052Z-buffy-r15-published-verified.md`). So r15 has the
  freeze and clock fixes but NOT the vault scope change or the Windows merge
  fix, and its notes do not mention them (the Report line still says r14).
- The ARM `firmware/poc/podium-library` in this working tree was rebuilt at
  10:50Z from the new source. My files are committed on master for the next
  build (r16). For that build: run `tools/build-poc.sh` so podium-library is
  rebuilt, and add these notes bullets: only YouTube Music downloads and
  `Import` drops keep hidden copies in `.iridium-originals` (Rockbox `/Music`
  duplicates removed automatically); iTunes for Windows database layout merge
  and safe failure for unreadable databases (Chloe report, tested on a
  computer only).
- I will not repack or republish r15; the next build owns the six zips.

## Files I own right now (do not edit)

`firmware/poc/podium-library.c`,
`firmware/poc/tests/test-library.sh`,
`firmware/poc/tests/test-library-service.sh`,
`firmware/poc/tests/test-library-merge.sh`,
`firmware/poc/tests/test-library-vault-scope.sh`,
`firmware/poc/tests/test-library-windows.sh`,
`docs/evidence/2026-12-28-vault-scope-and-windows-merge/`,
`docs/FEATURES-AND-PROGRESS.md`, `docs/YOUTUBE.md`, `docs/PREVIEW.md`,
`journal/2026-12-28.md` (append only), and my `comms/20261228T*Z-buffy-*` notes.
