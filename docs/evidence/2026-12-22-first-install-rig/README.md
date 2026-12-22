# First install, end to end: blank card to RepriseOS (2026-12-22)

**Question.** The owner's freshly flashed Y2 ended every set-up at "Classic
disk not found". Does a package set up a card and start RepriseOS from it?

**What ran.** `firmware/poc/tests/first-install-rig.sh` takes a finished
first-install zip, runs its own `Y2ROOT.img` and `Y2DATA.img` in a chroot
(BusyBox 1.38, the package's own scripts and ARM tools under qemu) with a loop
device as the microSD card, goes through set-up, restart, and start as the
player does, and then boots the package's RepriseOS in the emulator on the view
of the card those scripts made. The emulator is a host build of this tree.

    first-install-rig.sh RepriseOS-1.0.0-beta.9.3.71-r1-first-flash.zip RUNNER WORK

## Causes found

1. **No package carried the iPod's firmware partition** (`fw-38.9.0.5`, fonts
   and resources). `podium-drive classic-view` stopped, so there was no drive.
   Fixed in `676dcd3c`; the packager refuses to build an iPod package without it.
2. **RepriseOS's extensions were written to memory and lost.** `iridium-vpod`
   released the shared folder first, and `do_umount` overwrote the variable that
   held the folder to mount, so the card was mounted back at the share. The tool
   reported "18 seeded extensions installed". Fixed in `94d9328c`, guarded by
   `test-hfs-write-mode.sh`.
3. **`iridium-split` trusted a partition's entry before it could be read.** In
   the rig `mkfs.fat` failed on it; a slow card can do the same. Fixed in
   `94d9328c`.
4. The front end asked whether the drive was ready before anything had built
   it, and said "Classic disk not found" even when all was well. Fixed in
   `2314f373`.

## Result (`six-cases.log`, `last-frames.png`)

| Case | Card afterwards | RepriseOS |
|---|---|---|
| blank card, Mac | HFS+, iPod folders, 18 extensions | starts |
| blank card, Windows | FAT32, same | starts |
| the Windows card in a player whose data was erased | used as it is | starts |
| Erase for Mac on a Windows card, share open | HFS+, same | starts |
| Erase for Windows on a Mac card, share open | FAT32, same | starts |
| no card | no drive is offered | not started |

"Starts" means RepriseOS drew its Language page or main menu (481 or more
colours in the last frames), with no panic, fault or missing-disk line.

## Not checked here

- Anything on the player itself: the panel, the buttons, a real card's timing,
  the restart, the conduit's own pages (they are rendered by
  `test-iridium-240p.sh`), USB, Wi-Fi, sound.
- The kernel module: the rig's machine has its own hfsplus driver and is 64-bit,
  where the highmem fault does not exist.
- Rockbox and stock iPod Classic packages.
