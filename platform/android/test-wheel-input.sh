#!/bin/sh
# Run the display-only wheel input model host check in a temporary folder.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$JAVA_HOME/bin/javac" -d "$tmp/classes" \
    "$here/src/org/vpod/classic/VpodWheelInput.java" \
    "$here/test/VpodWheelInputTest.java"
"$JAVA_HOME/bin/java" -cp "$tmp/classes" org.vpod.classic.VpodWheelInputTest
