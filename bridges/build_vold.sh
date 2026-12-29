#!/usr/bin/env bash
# Rebuild hybrisdroid-vold against HADK AIDL sources (announces emulated;0 volume).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
AIDL="$HADK/prebuilts/build-tools/linux_musl-x86/bin/aidl"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
CRT_OBJ="$HADK/out/soong/.intermediates/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$HADK/out/soong/.intermediates/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
RT_LIB="$(find "$HADK/prebuilts/clang/host/linux-x86/clang-r510928" -name "libclang_rt.builtins-aarch64-android.a" | head -n 1)"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

VOLD_INC="$HADK/system/vold/binder"
GEN="$TMP/vold_gen"
HDR="$TMP/vold_hdr"
mkdir -p "$GEN" "$HDR"

"$AIDL" --lang=cpp -I"$VOLD_INC" \
  -I"$HADK/frameworks/native/aidl/binder" \
  -I"$HADK/frameworks/base/core/java" \
  -h"$HDR" -o"$GEN" \
  $(find "$VOLD_INC" -name "*.aidl") \
  "$HADK/frameworks/base/core/java/android/os/incremental/IncrementalFileSystemControlParcel.aidl"

"$CLANG" --target=aarch64-linux-android34 \
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter \
  -fno-rtti -fno-exceptions -nostdinc++ -nostdlib -nostdlib++ \
  -I"$HDR" \
  -I"$HADK/external/libcxx/include" \
  -I"$HADK/external/libcxxabi/include" \
  -I"$HADK/bionic/libc/include" \
  -I"$HADK/bionic/libc/kernel/uapi" \
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64" \
  -I"$HADK/bionic/libc/kernel/android/scsi" \
  -I"$HADK/bionic/libc/kernel/android/uapi" \
  -I"$HADK/frameworks/native/libs/binder/include" \
  -I"$HADK/frameworks/native/libs/binder/ndk/include_cpp" \
  -I"$HADK/system/core/libutils/include" \
  -I"$HADK/system/core/libsystem/include" \
  -I"$HADK/system/core/libcutils/include" \
  -I"$HADK/system/logging/liblog/include" \
  -I"$HADK/system/libbase/include" \
  "$DIR/hybrisdroid_vold.cpp" $(find "$GEN" -name "*.cpp") \
  -o "$DIR/hybrisdroid-vold" \
  "$CRT_OBJ" -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  -lbinder -lutils -lcutils -llog -lbase -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END" \
  -Wl,-dynamic-linker=/system/bin/linker64 -Wl,-rpath-link="$SYSROOT"

ls -lh "$DIR/hybrisdroid-vold"
