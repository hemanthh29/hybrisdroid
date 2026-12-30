#!/usr/bin/env bash
# Build & sign org.hybrisdroid.home (headless HOME shim APK replacing FallbackHome).
set -euo pipefail

HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
DIR="$(cd "$(dirname "$0")" && pwd)"
OUT_APK="$(dirname "$DIR")/hybrisdroid-home.apk"
WORK="/tmp/hd_home_shim"

AAPT2="$HADK/out/host/linux-x86/bin/aapt2"
JAVAC="$HADK/prebuilts/jdk/jdk21/linux-x86/bin/javac"
JAVA="$HADK/prebuilts/jdk/jdk21/linux-x86/bin/java"
D8="$HADK/out/host/linux-x86/bin/d8"
ZIPALIGN="$HADK/out/host/linux-x86/bin/zipalign"
SIGNAPK="$HADK/out/host/linux-x86/bin/signapk"
ANDROID_JAR="$HADK/prebuilts/sdk/31/public/android.jar"
[ -f "$ANDROID_JAR" ] || ANDROID_JAR="$HADK/prebuilts/sdk/31/system/android.jar"
CERT="$HADK/build/target/product/security/testkey.x509.pem"
KEY="$HADK/build/target/product/security/testkey.pk8"

rm -rf "$WORK"
mkdir -p "$WORK/classes" "$WORK/dex"

"$JAVAC" --release 11 -cp "$ANDROID_JAR" -d "$WORK/classes" "$DIR/HomeActivity.java" "$DIR/NotifListenerService.java" "$DIR/HybrisDroidInCallService.java" "$DIR/HybrisDroidBackService.java"
"$D8" --min-api 26 --lib "$ANDROID_JAR" --output "$WORK/dex" "$WORK/classes/org/hybrisdroid/home/"*.class
"$AAPT2" compile --dir "$DIR/res" -o "$WORK/res.zip"
"$AAPT2" link -I "$ANDROID_JAR" --manifest "$DIR/AndroidManifest.xml" "$WORK/res.zip" -o "$WORK/unsigned.apk"
(cd "$WORK/dex" && zip -q "$WORK/unsigned.apk" classes.dex)
"$ZIPALIGN" -f 4 "$WORK/unsigned.apk" "$WORK/aligned.apk"
"$JAVA" -Djava.library.path="$HADK/out/host/linux-x86/lib64" \
    -jar "$HADK/out/host/linux-x86/framework/signapk.jar" \
    "$CERT" "$KEY" "$WORK/aligned.apk" "$OUT_APK"
ls -lh "$OUT_APK"
echo "DONE: built $OUT_APK"
