#!/bin/sh
# Run the Get More catalog state check in a temporary folder.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
SDK=${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$JAVA_HOME/bin/javac" -classpath "$SDK/platforms/android-34/android.jar" \
    -d "$tmp/classes" \
    "$here/src/org/vpod/classic/VpodAndroidBridge.java" \
    "$here/src/org/vpod/classic/VpodInstallProgress.java" \
    "$here/src/org/vpod/classic/DriveSetup.java" \
    "$here/src/org/vpod/classic/VpodIcs.java" \
    "$here/test/VpodGetMoreStateTest.java"
"$JAVA_HOME/bin/java" -cp "$tmp/classes:$SDK/platforms/android-34/android.jar" \
    org.vpod.classic.VpodGetMoreStateTest "$tmp/work"
