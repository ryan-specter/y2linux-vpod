#!/bin/sh
# test-classic-ui: the production Classic machine's first UI frame, headless.
#
# The real test is tools/test-classic-ui, which is the command the plan of
# record names. This entry makes tools/test-all discover and gate it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
exec "$here/../../../tools/test-classic-ui"
