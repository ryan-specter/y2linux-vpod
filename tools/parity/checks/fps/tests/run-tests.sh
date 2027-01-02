#!/bin/sh
# Run the fps-gate unit tests plus the existing frame-capture fps arithmetic test.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../../../.." && pwd)

python3 -m unittest discover -s "$here" -p 'test_*.py' -v

# The existing reader test for the frameout pipe's fps arithmetic (one frame ->
# fps n/a, two frames -> a finite positive fps). The gate's reader uses the
# same formula.
if [ -f "$root/firmware/poc/tests/test-frame-capture-fps.sh" ]; then
    sh "$root/firmware/poc/tests/test-frame-capture-fps.sh"
else
    echo "run-tests: firmware/poc/tests/test-frame-capture-fps.sh not found (skipped)"
fi
