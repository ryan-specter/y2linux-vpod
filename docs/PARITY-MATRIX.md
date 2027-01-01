# vPod cross-platform parity matrix

Generated 2027-01-01T04:10:56Z by `tools/parity/run` from the check results in this document. Do not edit by hand: rerun the harness.

- Command: `tools/parity/run`
- Hosts selected: macos, linux, windows, android, ios, iridium-y2, y2reborn-sdk, y1
- Checks selected: macos-host, shared-runner, linux-host, windows-host, android-host, ios-host, iridium-y2-host, y2reborn-sdk-host, y1-host
- Mode: full
- Matrix JSON: `tools/parity/.out/matrix.json` (output dir `tools/parity/.out`)

## Legend

- **pass** — a check ran for that host and passed; the evidence path is the log or result it wrote.
- **fail** — a check ran and failed, timed out, or broke the check-module JSON contract.
- **skip** — a check ran (or the host is unreachable) and skipped; the reason is shown in the cell.
- **not-run** — no check module reported this row for that host in this run.

Cells combine every contributing check with precedence **fail > pass > skip**. Evidence paths are relative to the repository root unless absolute. Nothing in this table is inferred: a row with no check stays `not-run`.

## Matrix

| Feature | macos | linux | windows | android | ios | iridium-y2 | y2reborn-sdk | y1 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Boot | **fail**<br>`tools/parity/.out/evidence/shared-runner-macos/test-all-runs/20270101-040959/test-classic-ui.log` | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | **skip**<br>`tools/parity/.out/evidence/ios-host-ios/summary.log`<br>ios-host: test-ios-boot.sh is not present on the platform/ios branch checkout (uncommitted in another lane's worktree .cache/wt-ios) | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| Click wheel | **pass**<br>`tools/parity/.out/evidence/macos-host-macos/test-macos-host.log`<br>`tools/parity/.out/evidence/shared-runner-macos/test-all-runs/20270101-040959/test-wheel-pad.log` | **pass**<br>`tools/parity/.out/evidence/linux-host-linux/linux-host.log` | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | **skip**<br>`tools/parity/.out/evidence/android-host-android/summary.log`<br>android-host: test-wheel-input.sh is not present on the platform/android branch checkout (uncommitted in another lane's worktree .cache/wt-android) | **pass**<br>`tools/parity/.out/evidence/ios-host-ios/test-ios-model.log` | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| Buttons | **pass**<br>`tools/parity/.out/evidence/macos-host-macos/test-macos-host.log` | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| Audio playback | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| Video playback | **fail**<br>`tools/parity/.out/evidence/shared-runner-macos/test-all-runs/20270101-040959/test-video-yuv.log`<br>`tools/parity/.out/evidence/shared-runner-macos/test-all-runs/20270101-040959/test-video-mode.log`<br>`tools/parity/.out/evidence/shared-runner-macos/test-all-runs/20270101-040959/test-video-find.log`<br>`tools/parity/.out/evidence/shared-runner-macos/test-all-runs/20270101-040959/test-video-pace.log` | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| Video seeking | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| RepriseOS homebrew gameplay | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| Click-wheel games | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| High FPS | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |
| Save/restore | **fail**<br>`tools/parity/.out/evidence/shared-runner-macos/test-all-runs/20270101-040959/test-snapshot-guard.log` | not-run | **skip**<br>`tools/parity/.out/evidence/windows-host-windows/windows-host.log`<br>windows-host: Windows host cross-built (Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store)); runtime not executed (no Wi | not-run | not-run | not-run | not-run | **skip**<br>`tools/parity/.out/evidence/y1-host-y1/y1-host.log`<br>y1-host: no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |

## Coverage

| Host | pass | fail | skip | not-run |
| --- | --- | --- | --- | --- |
| macos | 2 | 3 | 0 | 5 |
| linux | 1 | 0 | 0 | 9 |
| windows | 0 | 0 | 10 | 0 |
| android | 0 | 0 | 1 | 9 |
| ios | 1 | 0 | 1 | 8 |
| iridium-y2 | 0 | 0 | 0 | 10 |
| y2reborn-sdk | 0 | 0 | 0 | 10 |
| y1 | 0 | 0 | 10 | 0 |

## Checks

| Check | Host | Status | Time | Evidence | Detail |
| --- | --- | --- | --- | --- | --- |
| macos-host | macos | **fail** | 136.1s | `tools/parity/.out/evidence/macos-host-macos/test-macos-host.log` | test-macos-host.sh exit 1: 12. Checking the toolbar firmware-name drag handle (click vs drag)... error: input file '/Users/ryan/Documents/GitHub/vpod-port/platform/macos/Sources/VpodMac/VpodPlay.swift' was modified during the build error: input file '/Users/ryan/Documents/GitHub/vpod-port/platform/m |
| shared-runner | macos | **fail** | 11.8s | `tools/parity/.out/evidence/shared-runner-macos/test-all.json` | tools/test-all exit 1 (failed: test-classic-ui, test-snapshot-guard, test-video-find) |
| linux-host | linux | **pass** | 0.3s | `tools/parity/.out/evidence/linux-host-linux/linux-host.log` | platform/linux make test PASS (host self-test) |
| windows-host | windows | **pass** | 5.4s | `tools/parity/.out/evidence/windows-host-windows/windows-host.log` | Windows host cross-build PASS: Docker vpod-mingw:latest compiled src/*.c -Werror and linked vpod-win.exe (direct + store); no runtime run (no Windows host/Wine); portable test sources absent on branch |
| android-host | android | **pass** | 33.9s | `tools/parity/.out/evidence/android-host-android/summary.log` | Android host check PASS: 1 javac/build step(s); APK build: pass; missing on branch: test-wheel-input.sh test-systems.sh test-battery.sh test-drive-setup.sh test-notices.sh |
| ios-host | ios | **skip** | 4.8s | `tools/parity/.out/evidence/ios-host-ios/summary.log` | platform/ios branch checkout lacks build.sh test-battery.sh test-notices.sh test-storage.sh build.sh test-ios-boot.sh (uncommitted in another lane's worktree .cache/wt-ios); 1 test step(s) ran |
| iridium-y2-host | iridium-y2 | **pass** | 0.1s | `tools/parity/.out/evidence/iridium-y2-host-iridium-y2/test-iridium-contract.log` | test-iridium-contract.sh PASS (host contract only; no Y2 device attached, feature rows need device checks) |
| y2reborn-sdk-host | y2reborn-sdk | **pass** | 0.3s | `tools/parity/.out/evidence/y2reborn-sdk-host-y2reborn-sdk/test-y2reborn-sdk.log` | test-y2reborn-sdk.sh PASS (SDK package/contract only; no device attached, feature rows need device checks) |
| y1-host | y1 | **skip** | 0.1s | `tools/parity/.out/evidence/y1-host-y1/y1-host.log` | no Y1 worktree or attached Y1 device on this Mac; Y1 hardware checks belong to the Y1 port author and the Y1/Y2 device lane |

## Reproduce

```sh
tools/parity/run
```

Contract and host notes: `tools/parity/README.md`.
