#!/bin/sh
# Run the macOS vPod Simulator: Liquid Glass iPod Classic shell + CoreAudio PCM +
# virtual drive sync + capability-gated RepriseOS/Rockbox host bridge.
#
# Optional environment variables:
#   VPOD_SYSTEM=reprise|osos|rockbox|podbox|rockpod   Guest OS to boot
#   VPOD_ACCURATE=1                                   Use Accurate mode
#   VPOD_FINISH=liquid-silver|liquid-black|anodized-silver
#   VPOD_VOLUME=0.25                                  Host volume (0.0..1.0)
#   VPOD_DISK=/path/to/vpod-drive.img                 Persistent virtual drive
#   VPOD_CAPTURE_PATH=/tmp/vpod.png                   Save window PNG after boot
#   VPOD_CAPTURE_DELAY=1.2                            Seconds after first frame
#   VPOD_CAPTURE_QUIT=1                               Exit cleanly after capture
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"

[ -x "$out/vpod-mac" ] && [ -x "$out/runner-host" ] && [ -x "$out/podium-library" ] || "$here/build.sh"

export VPOD_ROOT="$root"
cd "$root"
exec "$out/vpod-mac"
