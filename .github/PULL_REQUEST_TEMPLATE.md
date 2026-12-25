## What this fixes

One or two sentences. Link the issue or the test that exposed it.

## Which firmware exposed it, and which shared path it touches

Firmware and build hash:

Shared path (`firmware/runner/`, HAL, USB, Linux tool, extension helper):

## Firmware-agnostic check

- [ ] It branches on hardware or protocol state, not on a firmware name or a
      `mode` string (`AGENTS.md` 2a and 2c).
- [ ] Firmware-specific behaviour stays in that firmware's own project,
      extension (`.rvx`) or Rockbox add-on (`.rock`), not in the shared layer.
- [ ] A second firmware on the same path was exercised and its result is below.
- [ ] This does not include a private patch, credential, owner key or blob.

## Regression check

Name each firmware, build hash and result (pass, fail, or not run with the
reason). A regression in another firmware blocks this PR until it is fixed or
reverted.

| Path | Firmware | Result |
| --- | --- | --- |
| Classic | RepriseOS or osos 2.0.5 | |
| Classic | Rockbox | |
| Video (if the shared Video path changed) | retail Video | |
| Video (if the shared Video path changed) | Rockbox | |
| USB default/passthrough (if touched) | enumerate, mount, write, eject, replug per firmware | |

## Checks run

Paste the commands and their results, for example `tools/test-all`,
`tools/e2e-guest.sh`, the focused test, and any evidence folder under
`docs/evidence/` with the hashes and the camera or microphone capture.

## What was not checked

Name every check that could not run and why. A host-only result is "built, not
verified on a Y2", never "fixed".
