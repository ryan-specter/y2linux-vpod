#!/bin/sh
# agent-instance.sh: launch an isolated vPod Mac Simulator instance for
# automated testing, with its own virtual drive and Application Support state
# so it never shares a disk or window with a user's interactive instance.
#
# Usage:
#   platform/macos/agent-instance.sh [start|stop|status]
# Environment:
#   VPOD_AGENT_DATA=/tmp/vpod-mac-agent   Private data folder (disk image lives here)
#   VPOD_AGENT_PID=/tmp/vpod-mac-agent.pid
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"
data="${VPOD_AGENT_DATA:-/tmp/vpod-mac-agent}"
pidfile="${VPOD_AGENT_PID:-/tmp/vpod-mac-agent.pid}"
log="$data/instance.log"
cmd="${1:-start}"

case "$cmd" in
status)
    if [ -f "$pidfile" ] && kill -0 "$(cat "$pidfile")" 2>/dev/null; then
        echo "agent instance running pid $(cat "$pidfile") data $data"
    else
        echo "agent instance not running"
        exit 1
    fi
    ;;
stop)
    if [ -f "$pidfile" ]; then
        pid=$(cat "$pidfile")
        if kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
            sleep 1
            kill -9 "$pid" 2>/dev/null || true
        fi
        rm -f "$pidfile"
    fi
    pkill -f "runner-host .*$data" 2>/dev/null || true
    echo "agent instance stopped"
    ;;
start|run)
    [ -x "$out/vpod-mac" ] && [ -x "$out/runner-host" ] || "$here/build.sh"
    mkdir -p "$data"
    export VPOD_ROOT="$root"
    export VPOD_DATA_DIR="$data"
    export VPOD_DISK="$data/vpod-drive.img"
    export VPOD_SYSTEM="${VPOD_SYSTEM:-reprise}"
    export PATH="/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:$PATH"
    cd "$root"
    if [ "$cmd" = run ]; then
        exec "$out/vpod-mac"
    fi
    nohup "$out/vpod-mac" >"$log" 2>&1 </dev/null &
    echo $! > "$pidfile"
    echo "agent instance started pid $! data $data"
    ;;
*)
    echo "usage: $0 [start|stop|status]" >&2
    exit 2
    ;;
esac
