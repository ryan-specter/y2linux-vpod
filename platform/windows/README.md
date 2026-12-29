# vPod for Windows

Windows is a desktop app target for the same Classic machine. It is separate
from Iridium Linux and uses the shared `firmware/runner` core.

## Host scope

- Build the runner as a native Windows process (MSVC or MinGW-w64) or through
  a small POSIX compatibility layer. Windows is not a POSIX host: the current
  runner uses `<unistd.h>`, `<sys/mman.h>`, POSIX signals, `poll`, `mkfifo`,
  `pthread`, `fork`/`exec` helpers and low-address mappings. A Windows port
  needs a dedicated platform layer for process lifecycle, pipes/FIFOs
  (named pipe or TCP loopback alternative), memory backing (`CreateFileMapping`),
  and the interpreter entry. Do not fork the device models.
- Until that layer exists, WSL2 can run the Linux host, but that is not the
  native Windows target.
- UI: Win32/Direct2D or another native toolkit, showing `IPF1` frames from the
  runner, with click wheel and W/A/S/D, arrow keys, Enter, Space,
  Backspace/Escape support.

## Input and capabilities

Use the shared contract in `docs/PLATFORMS.md`: wheel `q`/`e`, Select `\n`,
Menu `M`, Left `B`, Right `F`, Play `P`, release bytes, and the keyboard map.
Absent hardware capabilities (FM radio, raw USB gadget) stay inactive.

## Current state

Scaffold only. No Windows build or run has been made or verified. The platform
portability work on `platform/macos` guards Linux-only APIs and adds a USB stub,
which is the starting point for a Windows platform layer, not a finished port.

## Engine

The portable interpreter (`interp.c`) is the expected first engine on Windows;
the existing ARM32 JIT requires executable guest memory and an ARM host.
Record any future engine and measurement here.
