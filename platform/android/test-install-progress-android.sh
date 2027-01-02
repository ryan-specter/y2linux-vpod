#!/bin/sh
# test-install-progress-android - the install-progress contract's in-process
# half (docs/INSTALL-PROGRESS.md) on the Android host: the Tracker reports
# the shared record fields (phase, percent slice, byte counts, ETA) and the
# formatters render "12.3 of 35.2 MB" and "2:41 remaining".
set -eu
here=$(cd "$(dirname "$0")" && pwd)
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
SDK=${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$JAVA_HOME/bin/javac" -classpath "$SDK/platforms/android-34/android.jar" \
    -d "$tmp/classes" \
    "$here/src/org/vpod/classic/VpodInstallProgress.java" \
    "$here/test/VpodInstallProgressTest.java"
"$JAVA_HOME/bin/java" -cp "$tmp/classes" org.vpod.classic.VpodInstallProgressTest
