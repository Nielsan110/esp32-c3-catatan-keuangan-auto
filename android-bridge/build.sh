#!/bin/bash
# Build APK tanpa Gradle: javac -> d8 -> aapt2 -> zipalign -> apksigner
set -e
cd "$(dirname "$0")"
SDK=/d/dev/android-sdk
BT=$SDK/build-tools/35.0.0
JAR=$SDK/platforms/android-35/android.jar
JDK=/d/dev/jdk-17.0.19+10
export JAVA_HOME=$JDK PATH="$JDK/bin:$PATH"
rm -rf out && mkdir -p out/classes out/dex
javac -source 8 -target 8 -bootclasspath "$(cygpath -w "$JAR");$(cygpath -w "$BT/core-lambda-stubs.jar")" -Xlint:-options -encoding UTF-8 \
  -d out/classes $(find src -name '*.java')
"$BT/d8.bat" --release --min-api 31 --lib "$JAR" --output out/dex $(find out/classes -name '*.class')
"$BT/aapt2.exe" link -o out/base.apk -I "$JAR" --manifest AndroidManifest.xml
(cd out/dex && "$BT/aapt.exe" add -k ../base.apk classes.dex >/dev/null)
"$BT/zipalign.exe" -f 4 out/base.apk out/aligned.apk
"$BT/apksigner.bat" sign --ks ~/.android/debug.keystore --ks-pass pass:android \
  --key-pass pass:android --out DompetBridge.apk out/aligned.apk
echo "OK -> $(pwd)/DompetBridge.apk"
