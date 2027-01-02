#!/bin/bash
# Creatures 2 Android port (Zeetures engine, C2 as intended): native cross-compile (CMake + NDK, SDL3 from the
# Zeetures tree's externals) + hand-rolled APK packaging (aapt2 + javac +
# d8 + zipalign + apksigner), the same approach as neo98-android-port.
# Release build, own keystore, arm64-v8a. No Gradle, no network needed
# beyond what is already in the tree (third_party/SDL3-3.4.8.tar.gz holds
# the SDLActivity Java sources matching the bundled SDL 3.4.8).
set -euo pipefail
cd "$(dirname "$0")"
ROOT=$PWD
SDK=${SDK:-~/android-sdk}
NDK=$SDK/ndk/28.2.13676358
BT=$SDK/build-tools/35.0.0
ANDROID_JAR=$SDK/platforms/android-34/android.jar
JAVA_HOME=${JAVA_HOME:-~/jdk/jdk-17.0.20.1+1}
export JAVA_HOME
PATH=$JAVA_HOME/bin:$PATH

# ---- native: libmain.so (Zeetures) + libSDL3.so ----
cmake -S . -B build-android -G "Unix Makefiles" \
  -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 \
  -DCMAKE_BUILD_TYPE=Release \
  -DOPENC2E_BUNDLED_SDL=ON -DOPENC2E_DEV_HOOKS=OFF \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF > build-android-config.log 2>&1 || {
    tail -30 build-android-config.log; exit 1; }
cmake --build build-android --target openc2e -j"$(nproc)"

mkdir -p android/lib/arm64-v8a
cp build-android/libmain.so android/lib/arm64-v8a/
cp build-android/externals/SDL3/libSDL3.so android/lib/arm64-v8a/
# libc++_shared: the NDK's, matching the toolchain that built the code
cp $NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so \
  android/lib/arm64-v8a/
NDK_BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
$NDK_BIN/llvm-strip android/lib/arm64-v8a/libmain.so android/lib/arm64-v8a/libSDL3.so \
  android/lib/arm64-v8a/libc++_shared.so

# Guard: fail packaging if any packaged .so has a GLOBAL undefined symbol
# no DT_NEEDED library provides at minSdk API 28 (the Neo98 android1
# dlopen crash). SDL3_mixer is linked statically into libmain.so.
python3 android/check_undefined.py

# ---- assets: Zeetures's own art + licences (no game data) ----
rm -rf android/assets
mkdir -p android/assets/zeetures-art
cp -r art/sprites/. android/assets/zeetures-art/
cp art/logo/zeetures.png android/assets/zeetures-art/zeetures-banner.png
cp COPYING android/assets/COPYING.txt
cp externals/SDL3/LICENSE.txt android/assets/SDL3-LICENSE.txt
cp README.md android/assets/README-Zeetures.md

# ---- Java: SDLActivity (from the SDL 3.4.8 release) + our activities ----
if [ ! -d third_party/SDL3-3.4.8/android-project ]; then
  (cd third_party && tar xzf SDL3-3.4.8.tar.gz SDL3-3.4.8/android-project)
fi
mkdir -p android/java/org/libsdl/app
cp third_party/SDL3-3.4.8/android-project/app/src/main/java/org/libsdl/app/*.java \
  android/java/org/libsdl/app/

cd android
mkdir -p build/classes build/dex
$BT/aapt2 compile --dir res -o build/res.zip
$BT/aapt2 link -o build/base.apk -I "$ANDROID_JAR" \
  --manifest AndroidManifest.xml -A assets build/res.zip \
  --min-sdk-version 28 --target-sdk-version 34

find java -name '*.java' > build/sources.txt
javac -encoding UTF-8 -source 8 -target 8 -cp "$ANDROID_JAR" \
  -d build/classes @build/sources.txt
$BT/d8 --release --lib "$ANDROID_JAR" --output build/dex \
  $(find build/classes -name '*.class')

# Assemble: base.apk + classes.dex + native libs (stored, page-aligned)
cp build/base.apk build/Zeetures-unsigned.apk
(cd build/dex && zip -q ../Zeetures-unsigned.apk classes.dex)
zip -q -0 build/Zeetures-unsigned.apk \
  lib/arm64-v8a/libmain.so lib/arm64-v8a/libSDL3.so lib/arm64-v8a/libc++_shared.so

$BT/zipalign -f -p 4 build/Zeetures-unsigned.apk build/Zeetures-aligned.apk

# Own release keystore (created once, load-bearing: keep it with the
# project; updates must be signed with the same key to install over)
if [ ! -f creatures2.keystore ]; then
  keytool -genkeypair -keystore creatures2.keystore -alias creatures2 \
    -keyalg RSA -keysize 2048 -validity 10000 \
    -storepass "$KEYSTORE_PASS" -keypass "$KEYSTORE_PASS" \
    -dname "CN=Creatures 2 Android, O=James, C=US"
fi
OUT=${OUT:-$ROOT/Zeetures.apk}
: "${KEYSTORE_PASS:?Set KEYSTORE_PASS to your keystore password}"
$BT/apksigner sign --v2-signing-enabled true --v3-signing-enabled true --ks creatures2.keystore --ks-key-alias creatures2 \
  --ks-pass "pass:$KEYSTORE_PASS" --key-pass "pass:$KEYSTORE_PASS" \
  --out "$OUT" build/Zeetures-aligned.apk
echo "built $OUT"
ls -la "$OUT"
