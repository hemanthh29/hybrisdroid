#!/usr/bin/env bash
# Build HybrisDroid minimal PulseAudio bridge HAL (64-bit ARM64 + 32-bit ARM).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CC="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang"
SYS64="$HADK/out/target/product/luigi/system/lib64"
SYS32="$HADK/out/target/product/luigi/system/lib"
CRT64_B="$(find "$HADK/out/soong/.intermediates/bionic/libc/libc" -path "*android_arm64_armv8-a_shared_apex*" -name "crtbegin_so.o" | head -n 1)"
CRT64_E="$(find "$HADK/out/soong/.intermediates/bionic/libc/libc" -path "*android_arm64_armv8-a_shared_apex*" -name "crtend_so.o" | head -n 1)"
CRT32_B="$(find "$HADK/out/soong/.intermediates/bionic/libc/libc" -path "*android_arm_armv*" -name "crtbegin_so.o" | head -n 1 || true)"
CRT32_E="$(find "$HADK/out/soong/.intermediates/bionic/libc/libc" -path "*android_arm_armv*" -name "crtend_so.o" | head -n 1 || true)"

COMMON_INC=(
  -I"$HADK/hardware/libhardware/include"
  -I"$HADK/hardware/libhardware/include_all"
  -I"$HADK/system/media/audio/include"
  -I"$HADK/system/core/libsystem/include"
  -I"$HADK/system/core/libcutils/include"
  -I"$HADK/system/logging/liblog/include"
  -I"$HADK/bionic/libc/include"
  -I"$HADK/bionic/libc/kernel/uapi"
  -I"$HADK/bionic/libc/kernel/android/uapi"
)

"$CC" --target=aarch64-linux-android34 -shared -fPIC -O2 -Wall -nostdlib \
  "${COMMON_INC[@]}" -I"$HADK/bionic/libc/kernel/uapi/asm-arm64" \
  "$CRT64_B" "$DIR/hybrisdroid_audio_hal.c" "$CRT64_E" \
  -L"$SYS64" -L"$SYS64/bootstrap" -llog -lc -lm -ldl \
  -o "$DIR/audio.primary.hybrisdroid.64.so"
ls -lh "$DIR/audio.primary.hybrisdroid.64.so"

if [ -d "$SYS32" ] && [ -n "$CRT32_B" ] && [ -n "$CRT32_E" ]; then
  "$CC" --target=armv7a-linux-androideabi34 -shared -fPIC -O2 -Wall -nostdlib \
    "${COMMON_INC[@]}" -I"$HADK/bionic/libc/kernel/uapi/asm-arm" \
    "$CRT32_B" "$DIR/hybrisdroid_audio_hal.c" "$CRT32_E" \
    -L"$SYS32" -L"$SYS32/bootstrap" -llog -lc -lm -ldl \
    -o "$DIR/audio.primary.hybrisdroid.32.so"
  ls -lh "$DIR/audio.primary.hybrisdroid.32.so"
else
  echo "Skipping 32-bit build (crtbegin_so.o for arm32 not found)"
fi
