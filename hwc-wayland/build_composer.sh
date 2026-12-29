#!/usr/bin/env bash
# Build HybrisDroid IComposer@2.1 zero-copy android_wlegl v2 service against HADK prebuilt libs.
set -euo pipefail

HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
CRT_OBJ="$HADK/out/soong/.intermediates/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$HADK/out/soong/.intermediates/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
OUT_DIR="/home/perry/Sailfish_OS/hybrisdroid/hwc-wayland"
GEN="$HADK/out/soong/.intermediates/hardware/interfaces/graphics"

# libclang_rt builtins (for __aarch64_* if needed)
RT_LIB=$(find "$HADK/prebuilts/clang/host/linux-x86/clang-r510928" -name "libclang_rt.builtins-aarch64-android.a" | head -n 1)

# Collect mapper/resources static or shared libs from out/soong
RESOURCES_SO=$(find "$SYSROOT" -name "android.hardware.graphics.composer@2.1-resources.so" 2>/dev/null | head -n 1 || true)
EXTRA_LIBS=()
if [ -n "$RESOURCES_SO" ]; then
  EXTRA_LIBS+=("-landroid.hardware.graphics.composer@2.1-resources")
else
  # Compile ComposerResources.cpp directly if not in system/lib64
  EXTRA_LIBS+=("$HADK/hardware/interfaces/graphics/composer/2.1/utils/resources/ComposerResources.cpp")
fi

"$CLANG" --target=aarch64-linux-android34 \
  -std=c++17 -O2 -Wall -Wno-format -fno-rtti -fno-exceptions -nostdinc++ -nostdlib -nostdlib++ \
  -I"$OUT_DIR" \
  -I"$HADK/hardware/interfaces/graphics/composer/2.1/utils/hal/include" \
  -I"$HADK/hardware/interfaces/graphics/composer/2.1/utils/passthrough/include" \
  -I"$HADK/hardware/interfaces/graphics/composer/2.1/utils/command-buffer/include" \
  -I"$HADK/hardware/interfaces/graphics/composer/2.1/utils/resources/include" \
  -I"$HADK/hardware/interfaces/graphics/mapper/2.0/utils/include" \
  -I"$HADK/hardware/interfaces/graphics/mapper/2.1/utils/include" \
  -I"$HADK/hardware/interfaces/graphics/mapper/3.0/utils/include" \
  -I"$HADK/hardware/interfaces/graphics/mapper/4.0/utils/include" \
  -I"$HADK/hardware/interfaces/graphics/common/1.0/default" \
  -I"$GEN/composer/2.1/android.hardware.graphics.composer@2.1_genc++_headers/gen" \
  -I"$GEN/mapper/2.0/android.hardware.graphics.mapper@2.0_genc++_headers/gen" \
  -I"$GEN/mapper/2.1/android.hardware.graphics.mapper@2.1_genc++_headers/gen" \
  -I"$GEN/mapper/3.0/android.hardware.graphics.mapper@3.0_genc++_headers/gen" \
  -I"$GEN/mapper/4.0/android.hardware.graphics.mapper@4.0_genc++_headers/gen" \
  -I"$GEN/common/1.0/android.hardware.graphics.common@1.0_genc++_headers/gen" \
  -I"$GEN/common/1.1/android.hardware.graphics.common@1.1_genc++_headers/gen" \
  -I"$GEN/common/1.2/android.hardware.graphics.common@1.2_genc++_headers/gen" \
  -I"$HADK/out/soong/.intermediates/system/libhidl/transport/base/1.0/android.hidl.base@1.0_genc++_headers/gen" \
  -I"$HADK/out/soong/.intermediates/system/libhidl/transport/manager/1.0/android.hidl.manager@1.0_genc++_headers/gen" \
  -I"$HADK/hardware/libhardware/include" \
  -I"$HADK/hardware/libhardware/include_all" \
  -I"$HADK/system/core/libutils/include" \
  -I"$HADK/system/core/libsystem/include" \
  -I"$HADK/system/core/libcutils/include" \
  -I"$HADK/system/core/libsync/include" \
  -I"$HADK/system/libhidl/base/include" \
  -I"$HADK/system/libhidl/transport/include" \
  -I"$HADK/system/libhwbinder/include" \
  -I"$HADK/system/libfmq/base" \
  -I"$HADK/system/libfmq/include" \
  -I"$HADK/system/logging/liblog/include" \
  -I"$HADK/system/libbase/include" \
  -I"$HADK/external/libcxx/include" \
  -I"$HADK/bionic/libc/include" \
  -I"$HADK/bionic/libc/arch-arm64/include" \
  -I"$HADK/bionic/libc/kernel/uapi" \
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64" \
  -I"$HADK/bionic/libc/kernel/android/uapi" \
  -I"$HADK/prebuilts/clang/host/linux-x86/clang-r510928/lib/clang/18/include" \
  -Wl,-dynamic-linker,/system/bin/linker64 \
  -Wl,-rpath-link,"$SYSROOT" \
  "$CRT_OBJ" \
  "$OUT_DIR/hybrisdroid_composer.cpp" \
  "${EXTRA_LIBS[@]}" \
  "$CRT_END" \
  -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  -l:android.hardware.graphics.composer@2.1.so \
  -l:android.hardware.graphics.mapper@2.0.so \
  -l:android.hardware.graphics.mapper@3.0.so \
  -l:android.hardware.graphics.mapper@4.0.so \
  -l:android.hardware.graphics.common@1.0.so \
  -l:android.hardware.graphics.common@1.1.so \
  -l:android.hardware.graphics.common@1.2.so \
  -lfmq -lhidlbase -lutils -lcutils -lsync -llog -lc++ -lc -lm -ldl \
  "$RT_LIB" \
  -o "$OUT_DIR/hybrisdroid-composer"

chmod 755 "$OUT_DIR/hybrisdroid-composer"
ls -lh "$OUT_DIR/hybrisdroid-composer"
