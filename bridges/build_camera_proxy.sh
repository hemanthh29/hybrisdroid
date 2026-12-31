#!/usr/bin/env bash
# Rebuild hybrisdroid-camera-host (AppSupport-style host Camera2 proxy daemon).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
SOONG="$HADK/out/soong/.intermediates"
CRT_OBJ="$SOONG/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$SOONG/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
RT_LIB="$(find "$HADK/prebuilts/clang/host/linux-x86/clang-r510928" -name "libclang_rt.builtins-aarch64-android.a" | head -n 1)"

CAM_PROV_GEN="$SOONG/hardware/interfaces/camera/provider/2.4/android.hardware.camera.provider@2.4_genc++_headers/gen"
CAM_DEV32_GEN="$SOONG/hardware/interfaces/camera/device/3.2/android.hardware.camera.device@3.2_genc++_headers/gen"
CAM_DEV10_GEN="$SOONG/hardware/interfaces/camera/device/1.0/android.hardware.camera.device@1.0_genc++_headers/gen"
CAM_CMN10_GEN="$SOONG/hardware/interfaces/camera/common/1.0/android.hardware.camera.common@1.0_genc++_headers/gen"
GFX_CMN10_GEN="$SOONG/hardware/interfaces/graphics/common/1.0/android.hardware.graphics.common@1.0_genc++_headers/gen"
BASE_GEN="$SOONG/system/libhidl/transport/base/1.0/android.hidl.base@1.0_genc++_headers/gen"
MGR_GEN="$SOONG/system/libhidl/transport/manager/1.0/android.hidl.manager@1.0_genc++_headers/gen"
MGR11_GEN="$SOONG/system/libhidl/transport/manager/1.1/android.hidl.manager@1.1_genc++_headers/gen"

"$CLANG" --target=aarch64-linux-android34 \
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter \
  -fno-rtti -fno-exceptions -nostdinc++ -nostdlib -nostdlib++ \
  -I"$CAM_PROV_GEN" -I"$CAM_DEV32_GEN" -I"$CAM_DEV10_GEN" -I"$CAM_CMN10_GEN" \
  -I"$GFX_CMN10_GEN" -I"$BASE_GEN" -I"$MGR_GEN" -I"$MGR11_GEN" \
  -I"$HADK/system/libfmq/base" \
  -I"$HADK/system/libfmq/include" \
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
  "$DIR/hybrisdroid_camera_host.cpp" \
  -o "$DIR/hybrisdroid-camera-host" \
  "$CRT_OBJ" -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  "$SYSROOT/android.hardware.camera.provider@2.4.so" \
  "$SYSROOT/android.hardware.camera.device@3.2.so" \
  "$SYSROOT/android.hardware.camera.common@1.0.so" \
  -lfmq -lhidlbase -lutils -lcutils -llog -lbase -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END" \
  -Wl,-dynamic-linker=/system/bin/linker64 -Wl,-rpath-link="$SYSROOT"

chmod 755 "$DIR/hybrisdroid-camera-host"
ls -lh "$DIR/hybrisdroid-camera-host"

"$CLANG" --target=aarch64-linux-android34 \
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter \
  -fno-rtti -fno-exceptions -nostdinc++ -nostdlib -nostdlib++ \
  -I"$CAM_PROV_GEN" -I"$CAM_DEV32_GEN" -I"$CAM_DEV10_GEN" -I"$CAM_CMN10_GEN" \
  -I"$GFX_CMN10_GEN" -I"$BASE_GEN" -I"$MGR_GEN" -I"$MGR11_GEN" \
  -I"$HADK/system/libfmq/base" \
  -I"$HADK/system/libfmq/include" \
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
  "$DIR/hybrisdroid_camera_proxy.cpp" \
  -o "$DIR/hybrisdroid-camera-proxy" \
  "$CRT_OBJ" -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  "$SYSROOT/android.hardware.camera.provider@2.4.so" \
  "$SYSROOT/android.hardware.camera.device@3.2.so" \
  "$SYSROOT/android.hardware.camera.common@1.0.so" \
  -lfmq -lhidlbase -lutils -lcutils -llog -lbase -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END" \
  -Wl,-dynamic-linker=/system/bin/linker64 -Wl,-rpath-link="$SYSROOT"

chmod 755 "$DIR/hybrisdroid-camera-proxy"
ls -lh "$DIR/hybrisdroid-camera-proxy"