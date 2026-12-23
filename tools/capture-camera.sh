#!/bin/sh
# Documented camera+mic recorder. The implementation lives with the other
# lab tests; this path is the one AGENTS.md and the agent protocol name.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec "$here/../firmware/poc/tests/capture-camera.sh" "$@"
