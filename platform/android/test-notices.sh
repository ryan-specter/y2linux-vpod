#!/bin/sh
# Run the guest restart/stop notice contract check (VpodNotices) in a
# temporary folder. See docs/GUEST-RESTART-NOTICES.md.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$JAVA_HOME/bin/javac" -d "$tmp/classes" "$here/src/org/vpod/classic/VpodNotices.java" "$here/test/NoticeTest.java"
"$JAVA_HOME/bin/java" -cp "$tmp/classes" org.vpod.classic.NoticeTest "$tmp/work"
