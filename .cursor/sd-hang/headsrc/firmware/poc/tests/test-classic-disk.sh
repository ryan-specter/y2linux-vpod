#!/bin/sh
# Run the Classic disk test from the suite's own directory.
exec "$(cd "$(dirname "$0")/../../.." && pwd)/tools/test-classic-disk" "$@"
