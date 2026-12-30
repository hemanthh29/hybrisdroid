#!/usr/bin/env bash
# Build hybrisdroid-net.jar (live Sailfish transport -> Android NetworkAgent mirror).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
JAVAC="${HADK}/prebuilts/jdk/jdk21/linux-x86/bin/javac"
ANDROID_JAR="${HADK}/prebuilts/sdk/34/system/android.jar"
D8="${D8:-/home/perry/.local/share/android/cmdline-tools/latest/bin/d8}"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

"$JAVAC" -source 11 -target 11 -cp "$ANDROID_JAR" -d "$TMP" "$DIR/HybrisDroidNet.java"
"$D8" --min-api 34 --lib "$ANDROID_JAR" --output "$DIR/hybrisdroid-net.jar" "$TMP"/*.class
ls -lh "$DIR/hybrisdroid-net.jar"
