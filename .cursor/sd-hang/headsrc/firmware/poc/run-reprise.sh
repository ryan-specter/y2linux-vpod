#!/bin/sh
# run-reprise: start the guest front end on the Classic image, from a detached
# session so the start survives the SSH connection the selector's stop takes
# down. It stops the selector and the running guest first (the front end owns
# /dev/fb0), then leaves the front end running in the foreground of this
# detached session, which is how the boot selectors start it too.
#
# The binary is the data-partition copy because the root filesystem has no
# room for a new system binary yet; both are byte-identical to the build.
set -u
/etc/init.d/S90conduit stop >/dev/null 2>&1
for p in /proc/[0-9]*; do
    case "$(cat "$p/comm" 2>/dev/null)" in
    podium-emulator|runner-y2|aplay) kill "${p#/proc/}" 2>/dev/null ;;
    esac
done
sleep 2
printf '%s' 'reprise' > /data/podium/mode
rm -f /data/podium/run/runner.log
exec /data/podium/bin/podium-emulator >/data/podium/logs/emulator-reprise.log 2>&1 </dev/null
