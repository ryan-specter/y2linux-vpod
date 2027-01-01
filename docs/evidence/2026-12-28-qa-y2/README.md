# QA verification bench and Y2 baseline (2026-12-28)

Machine: MacBook Air (Darwin) and the Innioasis Y2 over Wi-Fi SSH.
Agent: qa-y2 subagent. Time: 11:12-11:26Z.

No product source was edited. No guest was stopped and no flash was done.

## Access and sensors

- Y2 Wi-Fi SSH answered with the owner's password login. The existing local
  public key `~/.ssh/y2_ed25519.pub` was appended to
  `/root/.ssh/authorized_keys` on the Y2 (the file was empty), so batch SSH
  works and `tools/council doctor` now reports `player reachable`.
  `.cache/y2-host` (ignored) was updated to the current Y2 Wi-Fi address.
- Mac camera: `tools/cam-shot` succeeds (1280x720, frame 30).
- Mac microphone: `ffmpeg -f avfoundation -i :0` succeeds (48000 Hz mono).
- Real iPod Classic: `tools/mac-ipod-check` reports `volume=absent`,
  `disk=none`, `ipod_driver=present`; `diskutil list` has no iPod disk. No
  real Classic was attached, so paired Y2/Classic GUI evidence is **not
  tested on real hardware** this pass.
- Camera view: `cam-y2-baseline.png` and `cam-y2-baseline-1024.png` show the
  desk and a Logitech keyboard, **not the Y2 screen/wheel**. Camera proof of
  the Y2 is unavailable until the player is placed in the camera frame.
  Panel capture works and is used below.

## Y2 state at baseline

Build files on the Y2 (MD5):

| File | MD5 |
| --- | --- |
| `/data/podium/guest/runner-y2` | `16471af525e79d441df09a3cc4ade07c` |
| `/usr/bin/podium-emulator` | `3d49d4ab709a1e75374ff4c50f051090` |
| `/usr/bin/podium-radio` | `6e3752a8d7bf6aa7a0f73267284a2fc0` |
| `/usr/bin/podium-radio-ctl` | `682b208476f42eab525d13084cee77a6` |
| `/usr/bin/iridium-vpod` | `cf94184a40fd9d592b7f8d587b0e78f2` |

The installed guest is RepriseOS 0.5.5; `/data/podium/mode` is `reprise`.
The Y2 OS is Buildroot `baseline-323-1-g025c310b` (Y2Linux 6.18.56 kernel).

- Lock: absent (`NO_LOCK`) during the read-only checks.
- Panel: `panel-y2-baseline.png` (480x360) shows the Apple iPod
  **Synchronizing / Do not disconnect.** screen.
- USB gadget: `musb-hdrc.4.auto` is `configured`, `usbip-vudc.0` is
  `default`; `/data/podium/logs/usbd.log` says the guest's USB was offered to
  the computer at 11:06Z. The guest's disk is mounted on the Mac as
  `/Volumes/RYAN'S Y2` (`/dev/disk5s1`, FAT32, 108 GiB, 105 GiB free).
- Load average: 3.69 / 2.79 / 2.28 at 11:12Z; 3.25 / 3.28 / 2.75 at 11:20Z.
- Thermal zones: 61.5 C and 66.2 C at 11:12Z.
- Power (`/run/y2/power.json`): battery 51%, status Charging, state Normal,
  voltage 3,782,592 uV, design capacity 1,300,000 uAh, remaining estimate
  473,691 uAh, estimate percent 36%, confidence calibrated_estimate. Kernel
  `BAT0`: Charging, voltage 3,779,077-3,783,471 uV.
- Emulator present log tail:
  `present: frames=7920 gpu=0 avg_latency_us=18042 avg_cpu_us=25588`
  (raw status line, not an end-to-end owner latency measurement).

## FM baseline

`podium-radio-ctl fm-state` at 11:12Z:

```
available	1
jack	1
mode	off
powered	0
khz	87500
capture	plughw:0,2
```

`podium-radio-ctl acc-state`: `mic on`, `fm off`, `freq 98500`,
`mic_source internal`, `mic_available 1`, `fm_available 1`.
`/data/podium/fm-mode`, `fm-frequency`, `fm-stations` and `fm-device` are
absent/empty. The 3.5 mm plug is in the jack; the FM tuner is available,
powered off and in mode off. No FM tuning or playback was changed for this
baseline.

## Microphone baseline

`mic-baseline.wav` (4.0 s, 48 kHz mono) was captured with the Mac microphone
and judged with `tools/audio-mic-check --analyse`:

```
level        RMS -68.6 dBFS, peak -54.9 dBFS
flatness     0.511
crest        31.6
bands        low 100-400 Hz -72.9 dBFS, high 4-10 kHz -88.4 dBFS
clipping     0.000%
dropouts     1 over 4.0 s, longest 317 ms
room floor   quiet enough
verdict      silence
```

The Y2 was idle on the Synchronizing screen, so silence is expected. The
microphone path works; no music playback was audible during baseline.

## USB throughput baseline

The Mac wrote and read the Y2's USB disk while RepriseOS owned the port
(`/data/podium/logs/usb-bridge.log` shows 32 KiB bulk writes, op 0x2a):

| Test | Bytes | Time | Rate |
| --- | --- | --- | --- |
| Write 32 MiB (`dd if=/dev/zero ... bs=1m count=32`) | 33,554,432 | 20.807694 s | 1,612,597 B/s (1.54 MiB/s) |
| Read 32 MiB of existing 77 MiB `.mov` | 33,554,432 | 7.566174 s | 4,434,795 B/s (4.23 MiB/s) |

The read-after-write measurement was 0.0032 s (Mac page cache) and is
discarded. The temporary `.qa-y2-baseline.tmp` file was deleted afterwards.
This confirms the owner's slow-USB report: reads are about 4.2 MiB/s and
writes are about 1.5 MiB/s on this live Y2/cable/Mac setup. No USB mode or
gadget setting was changed.

## Colima baseline

Colima is running (aarch64, Docker 29.5.2, 23 images). `docker run` works;
`docker system df` still fails on the known missing containerd snapshot 5866.
Quick checks in `vpod-build`:

| Check | Result |
| --- | --- |
| `firmware/poc/tests/test-usb-remap.sh` | `test-usb-remap: ok`, `test-usb-in-chunks: ok` |
| `firmware/poc/tests/test-bt-route.sh` | `test-bt-route: PASS` |
| `firmware/poc/tests/test-flavour-boot.sh` | `test-flavour-boot: PASS` |
| `firmware/poc/tests/test-dock.sh` | `test-dock: ok (frame, identification, tuner, RDS, seek, jack, snapshot, USB roles)` |
| `firmware/poc/tests/test-usb-bridge-dwc2.sh` | `test-usb-bridge-dwc2: PASS` |
| `firmware/poc/tests/test-usb-cable-ask.sh` | `test-usb-cable-ask: ok` |
| `firmware/poc/tests/test-usb.sh` | `test-usb: ok` |
| `firmware/poc/tests/test-audio-mic-check.sh` | skipped in vpod-build (`no ffmpeg`) |

The Colima USB rig at `/home/ryan.guest/usbrig` (5.1 GiB) is still present
with `runner-host*`, disk images, `dummy_hcd` and `raw_gadget` modules loaded.
The full five-firmware Colima USB boot matrix was not run this baseline pass;
the existing `firmware/.cache/usbrig-rp/check-edge.txt` from 2026-12-25 shows
all five firmwares (`podbox`, `rockpod`, `rockbox`, `reprise`, `osos`) passing
mount/write/read/eject/replug with an older runner.

## Intermediate read-only observation (11:42-11:46Z)

While the perf-battery agent held and then released the lock, the live Y2 had
its newer `podium-emulator` deployed (md5 `fd9996cfda0c0158d72ed756cd036c9b`,
different from the baseline `3d49d4ab...`; `runner-y2` was still the baseline
`16471af5...`). Read-only checks showed:

- `/proc/<emulator>/fd` held only `/dev/input/event0` through `event5`; the
  stale deleted `/dev/input/event6` shown in the baseline perf evidence was
  gone. `perf-battery/hotplug.txt` shows the emulator still healthy after the
  `y2-testkeys` device was killed.
- Load average fell from 3.69 at baseline to 2.34 at 11:42Z and 1.42 at
  11:46Z; the panel was the RepriseOS **Connected / Eject before disconnecting.**
  screen (`panel-y2-1141.png`).
- FM state was `available=1 jack=1 mode=on powered=0 khz=87500` with the
  sibling FM probe active; no station playback or FM microphone proof was
  captured by QA yet.
- `/data` on the Y2 is 100% full (`/dev/mmcblk0p7`, 753.1 MiB, 724.8 MiB used,
  0 available). Biggest entries: `/data/iridium` 285.8 MiB, `/data/podium`
  429.5 MiB (`/data/podium/rb` 118.5 MiB, `split` 93.3 MiB, `fw-38.9.0.5`
  91.3 MiB). This is a live risk for uploads and logs; nothing was deleted.

## Not checked / gaps

- Mac camera frame does not include the Y2 screen/wheel; camera proof is
  `terminal/panel only: camera frame shows desk and keyboard`.
- Real iPod Classic is not attached; paired GUI checks are not tested on real
  hardware.
- No FM station playback, no music playback and no audio route switch were
  exercised in this read-only baseline.
- Full Colima guest boot matrix was not rerun in this pass; only quick
  host/Docker checks and the existing rig inventory were confirmed.
- Proof email: `tools/proof-mail` wrote `proof.txt` and `proof.eml` (2 attachments, 694,624 bytes). Sending was refused with `not sent: no credential: set $VPOD_PROOF_MAIL_PASS, or store the Gmail app password with security add-generic-password -a itsryanspecter@gmail.com -s vpod-proof-mail -w`. The evidence is ready to send when the main agent/owner supplies or uses the credential.
