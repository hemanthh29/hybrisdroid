#!/usr/bin/env bash
# Build hybrisdroid-supplicant (android.hardware.wifi.supplicant.ISupplicant/default v3 stub).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
SOONG="$HADK/out/soong/.intermediates"
CRT_OBJ="$SOONG/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$SOONG/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
RT_LIB="$(find "$HADK/prebuilts/clang/host/linux-x86/clang-r510928" -name "libclang_rt.builtins-aarch64-android.a" | head -n 1)"

GEN="/tmp/hd_suppl_aidl_gen"
COMMON_GEN="/tmp/hd_wifi_aidl_gen"
LIBS="/tmp/hd_wifi_libs"
OBJ="/tmp/hd_suppl_obj"
rm -rf "$OBJ" && mkdir -p "$OBJ"

FLAGS=(
  --target=aarch64-linux-android34
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter
  -fno-rtti -fno-exceptions -nostdinc++
  -I"$GEN/hdr"
  -I"$COMMON_GEN/hdr"
  -I"$HADK/frameworks/native/libs/binder/ndk/include_cpp"
  -I"$HADK/frameworks/native/libs/binder/ndk/include_ndk"
  -I"$HADK/frameworks/native/libs/binder/ndk/include_platform"
  -I"$HADK/system/core/libutils/include"
  -I"$HADK/system/logging/liblog/include"
  -I"$HADK/system/libbase/include"
  -I"$HADK/external/libcxx/include"
  -I"$HADK/external/libcxxabi/include"
  -I"$HADK/bionic/libc/include"
  -I"$HADK/bionic/libc/kernel/uapi"
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64"
  -I"$HADK/bionic/libc/kernel/android/uapi"
)

"$CLANG" "${FLAGS[@]}" -c "$DIR/hybrisdroid_supplicant.cpp" -o "$OBJ/main.o"

"$CLANG" --target=aarch64-linux-android34 -nostdlib -nostdlib++ \
  "$CRT_OBJ" "$OBJ/main.o" \
  "$LIBS/android.hardware.wifi.supplicant-V3-ndk.so" \
  "$LIBS/android.hardware.wifi.common-V1-ndk.so" \
  -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  -lbinder_ndk -llog -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END" \
  -Wl,-dynamic-linker=/system/bin/linker64 \
  -Wl,-rpath=/vendor/lib64 \
  -Wl,-rpath-link="$SYSROOT:$LIBS" \
  -o "$DIR/hybrisdroid-supplicant"

chmod 755 "$DIR/hybrisdroid-supplicant"
ls -lh "$DIR/hybrisdroid-supplicant"
