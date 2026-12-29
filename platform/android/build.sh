#!/bin/sh
# Build the dual-ABI Android vPod debug APK (arm64-v8a + armeabi-v7a) without Gradle.
#
# Requirements: Android SDK command-line tools, platform android-34,
# build-tools 34.0.0, NDK 26.1.10909125, and JDK 17.
# Output: platform/android/.build/vpod-debug.apk (minSdk 21).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"
rm -rf "$out/pkg" "$out/classes" "$out/dex"
mkdir -p "$out/obj/arm64-v8a" "$out/obj/armeabi-v7a" "$out/classes" "$out/dex" \
    "$out/pkg/lib/arm64-v8a" "$out/pkg/lib/armeabi-v7a"

SDK=${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}
BT="$SDK/build-tools/34.0.0"
PLATFORM="$SDK/platforms/android-34/android.jar"
NDK="$SDK/ndk/26.1.10909125"
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
JDK="$JAVA_HOME"
TOOLCHAIN=$(ls -d "$NDK/toolchains/llvm/prebuilt/"* | head -1)
export JAVA_HOME="$JDK"
export PATH="$JDK/bin:$BT:$PATH"

for f in "$BT/aapt2" "$BT/d8" "$BT/zipalign" "$BT/apksigner" "$PLATFORM" "$NDK" "$JDK/bin/javac"; do
    [ -e "$f" ] || { echo "vpod-android: missing $f" >&2; exit 1; }
done

SRCS="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c
dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c
disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c
interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c
s5l8702.c uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c
vcpu.c vdisk.c video.c"

build_abi() {
    abi="$1"
    cc="$2"
    extra="$3"
    echo "vpod-android: compiling shared Classic runner for $abi"
    objs=""
    for src in $SRCS; do
        obj="$out/obj/$abi/${src%.c}.o"
        if [ ! -f "$obj" ] || [ "$root/firmware/runner/$src" -nt "$obj" ]; then
            "$cc" -O2 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 $extra -I"$root/firmware/runner" \
                -Dmain=vpod_runner_main -fPIC -c "$root/firmware/runner/$src" -o "$obj"
        fi
        objs="$objs $obj"
    done
    jniobj="$out/obj/$abi/vpod_jni.o"
    "$cc" -O2 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 $extra -I"$root/firmware/runner" \
        -I"$JDK/include" -I"$JDK/include/darwin" -fPIC \
        -c "$here/jni/vpod_jni.c" -o "$jniobj"
    "$cc" -shared -o "$out/pkg/lib/$abi/libvpodrunner.so" \
        $objs "$jniobj" -lm -llog -Wl,-soname,libvpodrunner.so
}

build_abi arm64-v8a   "$TOOLCHAIN/bin/aarch64-linux-android21-clang"    ""
build_abi armeabi-v7a "$TOOLCHAIN/bin/armv7a-linux-androideabi21-clang" "-DVPOD_HOST_INTERP"

echo "vpod-android: compiling Java host"
"$JDK/bin/javac" -source 8 -target 8 -Xlint:-options \
    -classpath "$PLATFORM" -d "$out/classes" \
    "$here/src/org/vpod/classic/MainActivity.java" \
    "$here/src/org/vpod/classic/VpodView.java"
"$BT/d8" --lib "$PLATFORM" --min-api 21 --output "$out/dex" \
    $(find "$out/classes" -name '*.class')

echo "vpod-android: packaging APK"
"$BT/aapt2" link -o "$out/base.apk" -I "$PLATFORM" \
    --manifest "$here/AndroidManifest.xml" \
    --min-sdk-version 21 --target-sdk-version 34
cp "$out/base.apk" "$out/unsigned.apk"
cp "$out/dex/classes.dex" "$out/pkg/classes.dex"
(cd "$out/pkg" && zip -q -r "$out/unsigned.apk" classes.dex lib)
"$BT/zipalign" -f -p 4 "$out/unsigned.apk" "$out/aligned.apk"

KS="$out/debug.keystore"
if [ ! -f "$KS" ]; then
    "$JDK/bin/keytool" -genkeypair -keystore "$KS" -storepass android -keypass android \
        -alias androiddebugkey -dname "CN=Android Debug,O=Android,C=US" \
        -keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
fi
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
    --ks-key-alias androiddebugkey --out "$out/vpod-debug.apk" "$out/aligned.apk"
"$BT/apksigner" verify --verbose "$out/vpod-debug.apk" | head -4
echo "vpod-android: built $out/vpod-debug.apk (arm64-v8a + armeabi-v7a)"
