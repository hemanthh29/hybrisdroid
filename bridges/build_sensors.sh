#!/usr/bin/env bash
# Rebuild hybrisdroid-sensors (ISensors@1.0 HIDL bridge <- Sailfish sensorfw).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
SOONG="$HADK/out/soong/.intermediates"
CRT_OBJ="$SOONG/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$SOONG/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
RT_LIB="$(find "$HADK/prebuilts/clang/host/linux-x86/clang-r510928" -name "libclang_rt.builtins-aarch64-android.a" | head -n 1)"

SENS10_GEN="$SOONG/hardware/interfaces/sensors/1.0/android.hardware.sensors@1.0_genc++_headers/gen"
BASE_GEN="$SOONG/system/libhidl/transport/base/1.0/android.hidl.base@1.0_genc++_headers/gen"
MGR_GEN="$SOONG/system/libhidl/transport/manager/1.0/android.hidl.manager@1.0_genc++_headers/gen"
MGR11_GEN="$SOONG/system/libhidl/transport/manager/1.1/android.hidl.manager@1.1_genc++_headers/gen"

"$CLANG" --target=aarch64-linux-android34 \
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter \
  -fno-rtti -fno-exceptions -nostdinc++ -nostdlib -nostdlib++ \
  -I"$SENS10_GEN" -I"$BASE_GEN" -I"$MGR_GEN" -I"$MGR11_GEN" \
  -I"$HADK/system/libfmq/base" \
  -I"$HADK/system/libhidl/base/include" \
  -I"$HADK/system/libhidl/transport/include" \
  -I"$HADK/system/libhwbinder/include" \
  -I"$HADK/system/core/libutils/include" \
  -I"$HADK/system/core/libsystem/include" \
  -I"$HADK/system/core/libcutils/include" \
  -I"$HADK/system/logging/liblog/include" \
  -I"$HADK/system/libbase/include" \
  -I"$HADK/external/libcxx/include" \
  -I"$HADK/external/libcxxabi/include" \
  -I"$HADK/bionic/libc/include" \
  -I"$HADK/bionic/libc/kernel/uapi" \
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64" \
  -I"$HADK/bionic/libc/kernel/android/scsi" \
  -I"$HADK/bionic/libc/kernel/android/uapi" \
  "$DIR/hybrisdroid_sensors.cpp" \
  -o "$DIR/hybrisdroid-sensors" \
  "$CRT_OBJ" -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  "$SYSROOT/android.hardware.sensors@1.0.so" \
  -lhidlbase -lutils -lcutils -llog -lbase -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END" \
  -Wl,-dynamic-linker=/system/bin/linker64 -Wl,-rpath-link="$SYSROOT"

ls -lh "$DIR/hybrisdroid-sensors"
