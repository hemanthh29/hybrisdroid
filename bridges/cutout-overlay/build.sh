#!/usr/bin/env bash
# Build & sign org.hybrisdroid.overlay.statusbar (static RRO reserving
# Sailfish camera cutout height in portrait without landscape black bars).
# Usage: ./build.sh [portrait_cutout_px]
set -euo pipefail

HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
DIR="$(cd "$(dirname "$0")" && pwd)"
PORTRAIT_PX="${1:-100}"
OUT_APK="$(dirname "$DIR")/hybrisdroid-statusbar.apk"
WORK="/tmp/hd_statusbar_rro"

AAPT2="$HADK/out/host/linux-x86/bin/aapt2"
JAVA="$HADK/prebuilts/jdk/jdk21/linux-x86/bin/java"
ZIPALIGN="$HADK/out/host/linux-x86/bin/zipalign"
ANDROID_JAR="$HADK/prebuilts/sdk/31/public/android.jar"
[ -f "$ANDROID_JAR" ] || ANDROID_JAR="$HADK/prebuilts/sdk/31/system/android.jar"
CERT="$HADK/build/target/product/security/testkey.x509.pem"
KEY="$HADK/build/target/product/security/testkey.pk8"

rm -rf "$WORK"
mkdir -p "$WORK/res/values"

cat > "$WORK/res/values/dimens.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<resources>
    <dimen name="status_bar_height">${PORTRAIT_PX}px</dimen>
    <dimen name="status_bar_height_default">${PORTRAIT_PX}px</dimen>
    <dimen name="status_bar_height_portrait">${PORTRAIT_PX}px</dimen>
    <dimen name="status_bar_height_landscape">28dp</dimen>
    <dimen name="navigation_bar_height">0px</dimen>
    <dimen name="navigation_bar_height_landscape">0px</dimen>
    <dimen name="navigation_bar_frame_height">0px</dimen>
    <dimen name="navigation_bar_width">0px</dimen>
</resources>
EOF

"$AAPT2" compile --dir "$WORK/res" -o "$WORK/res.zip"
"$AAPT2" link -I "$ANDROID_JAR" --manifest "$DIR/AndroidManifest.xml" "$WORK/res.zip" -o "$WORK/unsigned.apk"
"$ZIPALIGN" -f 4 "$WORK/unsigned.apk" "$WORK/aligned.apk"
"$JAVA" -Djava.library.path="$HADK/out/host/linux-x86/lib64" \
    -jar "$HADK/out/host/linux-x86/framework/signapk.jar" \
    "$CERT" "$KEY" "$WORK/aligned.apk" "$OUT_APK"
ls -lh "$OUT_APK"
echo "DONE: built $OUT_APK (portrait=${PORTRAIT_PX}px)"
