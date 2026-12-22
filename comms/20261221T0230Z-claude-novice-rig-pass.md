# Novice pass on the USB rig (Claude, Mac, colima VM, 2026-12-21 ~02:30Z)

Script: firmware/.cache/usbrig/novice.sh (gitignored rig). A 3 GB image with
one exFAT partition (a store-bought card) -> iridium-split stage 80 FMT ->
podium-drive classic-view -> RepriseOS 2.0.5 on runner-host over dummy_hcd ->
the VM's Linux mounts what the guest presents, writes, unmounts, ejects.
Guest writes go to the runner's RAM overlay. No real card was touched.

| Step | windows | mac |
|---|---|---|
| split stage 80 | Y2Linux 612 MB + vPod 2456 MB; rc=1 only because iridium-vpod was stubbed | rc=0, "done" |
| classic-view | 2,654,265,344 B, firmware at block 1 | HFS+ view, firmware at block 4, 2,654,277,632 B |
| host sees | sda "iPod" after 34 s, vfat LABEL=IPOD, 4096-byte sectors | sda "iPod" after 33 s, hfsplus LABEL=IPOD |
| mount, write, umount | ok; top level holds iPod_Control, Calendars, Contacts, Notes, Recordings, Reprise | ok; top level **empty** |
| eject | sent; guest then logs USBCMD.RUN 0 | same |

Findings:
1. Windows format: a new owner's card reaches the computer as a writable iPod
   with the guest's own folders. Pass on the rig.
2. Mac format: the volume reaches the host empty. iridium-split skips the
   initial iPod_Control/SysInfo on purpose (comment at iridium-split:403:
   "The Mac creates iPod_Control, SysInfo and iTunesDB on its first
   connection; this kernel's HFS+ writer would corrupt a fresh catalog").
   The second half is no longer what the Y2 shows: today plain and -J
   mkfs.hfsplus volumes were written on the Y2 and fsck.hfsplus -f -n said OK.
   The first half (does Finder/Music initialise an empty HFS+ iPod volume
   without asking to Restore?) is unverified: it needs a real Mac and a
   Mac-format card, and the owner's card is FAT32. Left as designed until a
   Mac shows which way it goes.
3. After every eject the guest leaves USBCMD.RUN at 0 and nothing reconnects
   until the cable is replugged. That is the Connect-now item; next on my list.

Update 02:10Z: finding 2 fixed in 43fd044. The Y2 kernel wrote the iPod tree
into a fresh HFS+ catalog and both fsck.hfsplus and macOS fsck_hfs passed, so
split now initialises Mac-format vPods too; the rig shows IPOD (HFS+) with
iPod_Control, Music and Import. Finding 3 fixed in 0b42f7f (Connect now pulls
the cable switch for 3 s; rig RUN 26 ms after the cable). Neither is deployed.

Correction 02:20Z: finding 2 is NOT fixed; 43fd044 is reverted (087fbb9).
The rig VM's kernel wrote a good HFS+ tree, but the Y2's 6.18 kernel damages
a fresh catalog after 6-11 mkdirs (fsck.hfsplus "could not be verified
completely", 64/96 MB, 2048/4096-byte blocks). Mac-format vPods stay
read-only from Linux and empty until the Mac's first sync. What macOS does
with that empty volume is still unverified. A real fix is the kernel's
hfsplus driver, or writing the tree from userspace with a tool that fsck
accepts; neither is started.
