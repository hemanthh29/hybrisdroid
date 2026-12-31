#!/usr/bin/env bash
# Rebuild hybrisdroid-health (read-only, non-root IHealth V3 AIDL bridge).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
SOONG="$HADK/out/soong/.intermediates"
CRT_OBJ="$SOONG/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$SOONG/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
RT_LIB="$(find "$HADK/prebuilts/clang/host/linux-x86/clang-r510928" -name "libclang_rt.builtins-aarch64-android.a" | head -n 1)"

HEALTH_GEN="$SOONG/hardware/interfaces/health/aidl/android.hardware.health-V3-ndk-source/gen/include"
HEALTH_LIB="${HEALTH_LIB:-$HADK/out/target/product/luigi/recovery/root/system/lib64/android.hardware.health-V3-ndk.so}"

"$CLANG" --target=aarch64-linux-android34 \
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter \
  -fno-rtti -fno-exceptions -nostdinc++ -nostdlib -nostdlib++ \
  -I"$HEALTH_GEN" \
  -I"$HADK/frameworks/native/libs/binder/ndk/include_cpp" \
  -I"$HADK/frameworks/native/libs/binder/ndk/include_ndk" \
  -I"$HADK/frameworks/native/libs/binder/ndk/include_platform" \
  -I"$HADK/system/logging/liblog/include" \
  -I"$HADK/system/libbase/include" \
  -I"$HADK/external/libcxx/include" \
  -I"$HADK/external/libcxxabi/include" \
  -I"$HADK/bionic/libc/include" \
  -I"$HADK/bionic/libc/kernel/uapi" \
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64" \
  -I"$HADK/bionic/libc/kernel/android/scsi" \
  -I"$HADK/bionic/libc/kernel/android/uapi" \
  "$DIR/hybrisdroid_health.cpp" \
  -o "$DIR/hybrisdroid-health" \
  "$CRT_OBJ" -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  "$HEALTH_LIB" -lbinder_ndk -llog -lbase -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END" \
  -Wl,-dynamic-linker=/system/bin/linker64 -Wl,-rpath-link="$SYSROOT"

chmod 755 "$DIR/hybrisdroid-health"
ls -lh "$DIR/hybrisdroid-health"