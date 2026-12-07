# Automated testing

`tools/test-all` is the single automated entry point for the host tests, the
ARM build and a read-only health check of a connected player. It is the command
to run after a change, and the command to leave running while iterating.

```sh
tools/test-all                     # host tests + build (when needed) + live check
tools/test-all --only usb          # one area, still includes the live check
tools/test-all --watch             # rerun after every source change
tools/test-all --list              # show what is discovered, without running
```

The exit status is 0 when every test passed or skipped, 1 when a test failed or
timed out, and 2 for a setup error.

## What runs

The runner discovers `firmware/poc/tests/test-*.sh`, `test-*.py` and
`firmware/test_iridium_data.py`. It never treats a `.c` helper as a test. Each
one gets its own timeout (240 s by default) and process group; a test that
leaves a helper or a child process behind is terminated instead of blocking the
suite.

The host tier covers the pieces that can be checked without a player:

- USB presentation and ownership (`test-usb`, `test-usb-presentation`,
  `test-usbd-adopt`, `test-usbd-guest`, `test-port`);
- the guest bridge's descriptor remapping, power sense and endpoint chunks;
- the FM remote and car-stereo accessory (`test-dock`, `test-accessory`);
- the Quick Menu and its USB, accessory and YouTube entries;
- the library, `iTunesDB`, Rockbox roots, game bundles and package builders;
- the boot-image writer and the package writers' atomic cleanup;
- the runner self-test (`test-test-runner`).

`tools/build-poc.sh` builds the ARM programs. The default `--build auto` policy
runs it when the runner artifact is missing or any source file is newer, so a
normal test pass checks that the changed source still cross-builds. A machine
without an ARM compiler or a working Docker daemon records the build as skipped
with the reason instead of turning the whole run red.

## The live check

With `--device auto` (the default), the runner tries Wi-Fi SSH at
`192.168.1.229` (the lease measured on 2026-12-07; `Y2_HOST` overrides it) and
then USB SSH at `10.42.0.1`. It runs one read-only probe and records:

- the platform flags, the USB idle mode and the current mode;
- the `podium-usbd`, `podium-conduit`, `runner-y2` and `podium-msc` processes;
- the gadget's bound UDC, linked functions, bridge marker and port owner;
- `podium-usb check` and `podium-usb view`;
- listeners, mounted filesystems and the tail of `dmesg`.

A held `/data/podium/LOCK` turns the live check into a skip: another agent is
performing a hardware operation, and probing the port at that moment would
produce a misleading result. The runner never writes the lock, never starts or
stops a guest, and never changes the USB presentation. `--device required`
makes an unreachable player a failure; `--device off` omits the tier.

The live check catches a dead `podium-usbd`, duplicate daemons, a failed
`podium-usb check`, repeated gadget bind/start failures and a guest running
without the Wi-Fi SSH gate. It does not pretend to prove enumeration, SCSI
transfer, a Finder/iTunes sync, HID input, an iAP accessory or a physical cable
pull. Those need a hardware session with the device and, for the guest's own
USB, a computer and cable; see `docs/USB-ACCESS.md` and `AGENTS.md` for the
lock and recovery rules.

## Driving a guest with scripted presses

`tools/e2e-guest.sh` tests what a unit test cannot: the panel, the guest's
input path and the runtime's key interface. It switches to a firmware, waits
for its first frame, then writes key bytes into the front end's test-key
interface and checks after every step that the guest is still running, still
servicing interrupts, and still presenting frames.

```sh
tools/e2e-guest.sh --host root@192.168.1.229 --modes "rockbox:podbox ipod"
tools/e2e-guest.sh --no-restart --keys "MeeqB"        # the guest already up
```

Every capital letter is sent as a press *and* a release. That is not a detail:
a press with no release is a key held down, and the front end has its own
gestures on held keys (hold Menu to leave a guest), so a script that sends one
byte per button would end the guest it is testing.

The script takes the device lock itself, refuses a lock that another job still
holds, and leaves a guest running when it finishes. The USB check can only
report what the bridge log holds: enumerating a guest needs a computer on the
cable, which a script running on the player cannot create. That line says
`SKIP` when there was none.

## Reports and watch mode

Every run writes `firmware/.cache/tests/<timestamp>/report.json`, one log per
test and `live-player.log` for the probe. `--json PATH` writes the same report
where a CI or a script expects it. The report contains the status, duration,
exit code, log path, a short detail and the last part of the output for each
test, plus the build and device results.

`--watch` runs once and then polls the source files, rebuilding and rerunning
after an edit. It intentionally ignores `firmware/.cache`, `firmware/out` and
generated binaries. Use it for an implementation loop; use a single run for a
hand-off or a check before deploying. `--iterations N` repeats the same suite
to expose flakiness.

## Audio is judged with a microphone, quietly

Logs can report a healthy byte rate while what leaves the speaker is a hiss,
a buzz or nothing at all, so playback is not "verified" until it has been
recorded. `tools/audio-mic-check` plays real music on the player at a low
level, records it with this computer's microphone and reports whether the
recording is music, noise, silence, a clipped capture or an unmeasured run
(exit 0/1/2/3). Every test, repair and iteration on audio ends with it.

```sh
# the device already plays a track (the usual check after a guest starts one)
tools/audio-mic-check --seconds 8

# or let the check play a real WAV on the player itself
tools/audio-mic-check --seconds 8 --play /media/sd/.check.wav
```

Rules it enforces or asks for:

- **Quiet.** Output is set to 15% (capped at 40%) before anything plays and
  re-applied every second while recording, so a guest's own codec write, a
  volume key or a route change cannot raise the device under the recording.
  Nothing in the tool turns the player up; people live next to it.
- **No synthetic tones.** The source is a real song, always.
- **A quiet room.** The microphone hears the room, so the check refuses to run
  while this computer is playing audio on an audible output (mute it for the
  duration, or pass `--allow-room` knowingly). An operator must also make sure
  nothing else in the room is playing; a recording that matches no known
  source cannot identify one.
- **An honest capture.** The microphone gain is set to 30% by default; a
  clipped capture is reported as such rather than judged.

The report lands next to the recording (`capture.wav` and `report.txt`), so a
check leaves the evidence that decided it.

## Adding a test

Add an executable `firmware/poc/tests/test-<area>.sh` (or `.py`) that exits 0 on
success and prints `SKIP <reason>` when its prerequisites are absent. It is
discovered automatically. A test must use a temporary directory and must not
write `/data/podium`, the gadget, the panel or a live drive; device-mutating
checks need their own locked procedure, not the default suite.

The runner's own behaviour is covered by
`firmware/poc/tests/test-test-runner.py`: discovery uniqueness, skip and
timeout handling, filter order, report shape, the live-probe parser and the
watch snapshot.
