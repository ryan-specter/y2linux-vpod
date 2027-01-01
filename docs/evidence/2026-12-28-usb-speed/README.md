# USB sync speed, host eject and Alternative-mode authentication (2026-12-28)

## Default (guest's own USB) throughput

Measured on the live Y2 connected to the Mac (`/Volumes/RYAN'S Y2`, FAT32,
108 GiB, 4096-byte logical blocks), 32-64 MiB files written through the
mounted volume and read back cold:

| Direction | Before this work | After direct ATA write | Notes |
| --- | --- | --- | --- |
| Write | 1.54 MiB/s (32 MiB in 20.8 s) | **7.4-7.7 MB/s** (32 MiB in 4.32 s; 64 MiB at 7.65 MB/s) | `docs/evidence/2026-12-28-usb-eject-speed/usb-test.txt`; earlier baseline in `docs/evidence/2026-12-28-qa-y2/README.md` |
| Cold read | 4.23 MiB/s (32 MiB in 7.57 s) | **5.90 MB/s** | measured on Y2 with `F_NOCACHE` after the direct-write fix |

Root cause of the write bottleneck: with `PODIUM_DISK_VIEW=1`, guest ATA
writes went into a 128 MiB in-RAM write-back sector cache (`ro_ov_put`), and
`ro_ov_flush_one()` mirrored each dirty sector with a separate 512-byte
`mach_disk_write()`. A full cache meant 262,144 individual writes on the guest
thread while a USB sync was running. `s5l_ata_write()` now writes directly to
the view's writable extents (keeping only refused writes in RAM), so the
guest thread no longer owns a long flush pause. The same fix removes the
stall that made the board hot during Finder/Music disk activity.

## Alternative (Linux `podium-msc`) mode

`podium-msc` exports the same volume range and 4096-byte block size as the
guest (`podium-drive export-spec` = `16777216 116459044864 4096`). Cached
Alternative-mode transfers measured **28.8 MB/s**. Host eject now treats
START STOP UNIT with Start=0 as eject for both LoEj=0 (macOS, CDB[4]=0x00)
and LoEj=1 (Linux, 0x02), while Start=1 remains load/start. Per-5-second
I/O statistics (`podium-msc` io lines) separate USB transport time, backing
disk time and FUA flushes.

### iTunes/Finder authentication failure root cause

The volume mounted in Alternative mode, but `AMPDevicesAgent` logged:

```
audioCodecInfo->codecType != kUnknownDeviceAudioCodecType
RegisterIPodDevice() - device authentication failed
setup> RegisterIPodDevice failed (1138)
```

`podium-msc` was serving the 3115-byte `/data/podium/real/SysInfoExtended`,
which carries the identity fields only. The RepriseOS guest itself serves a
complete 13,119-byte 2.0.5 Classic Checkpoint (SysInfoExtended) with
`AudioCodecs`, format records and build fields. `podium-msc` now expands a
short iPod Classic Checkpoint to that full guest record, patching the active
identity values (serial, GUID, family, build, USB ids) and the volume format
(FAT32/HFS+ from the checkpoint or the backing volume).

## Not covered here

- Windows iTunes was not available on this rig; the host-eject and
  Alternative-mode authentication tests ran on macOS.
- Rockbox/fork passthrough remains on the bridge path and shares the runner
  disk fix; its transfer timing was not re-measured in this pass.
