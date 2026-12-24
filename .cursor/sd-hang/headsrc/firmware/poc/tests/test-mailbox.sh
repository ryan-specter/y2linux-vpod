#!/bin/sh
# The mailbox's own mechanics for tools/test-all.
exec "$(cd "$(dirname "$0")/../../.." && pwd)/tools/mailbox" selftest
