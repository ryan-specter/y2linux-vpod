#!/bin/sh
# The council/mailbox contract (peer wake, note lifecycle) for tools/test-all.
exec "$(cd "$(dirname "$0")/../../.." && pwd)/tools/test-council-mail"
