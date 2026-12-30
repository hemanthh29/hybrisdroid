#!/usr/bin/env bash
# Build hybrisdroid-wifinl80211 (Android 14 wifinl80211 / wificond AIDL bridge).
# Reads live Sailfish scan results from /data/local/tmp/hybrisdroid_wifi.json.
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
AIDL_CPP="$HADK/out/host/linux-x86/bin/aidl-cpp"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
SOONG="$HADK/out/soong/.intermediates"
CRT_OBJ="$SOONG/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$SOONG/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
RT_LIB="$(find "$HADK/prebuilts/clang/host/linux-x86/clang-r510928" -name "libclang_rt.builtins-aarch64-android.a" | head -n 1)"

WIFICOND_DIR="$HADK/system/connectivity/wificond"
GEN="/tmp/hd_wificond_gen"
OBJ="/tmp/hd_wificond_obj"
rm -rf "$GEN" "$OBJ"
mkdir -p "$GEN/hdr/wificond" "$GEN/src" "$OBJ"
cat > "$GEN/hdr/wificond/logging_utils.h" <<'EOF'
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace android::wificond {
struct LoggingUtils {
  template <typename T> static std::string GetMacString(const T&) { return ""; }
  static std::string GetSsidString(const std::vector<uint8_t>&) { return ""; }
  static std::string GetStringForLog(const std::vector<uint8_t>&) { return ""; }
};
}
EOF

AIDL_IFACES=(
  DeviceWiphyCapabilities
  IApInterface
  IApInterfaceEventCallback
  IClientInterface
  IInterfaceEventCallback
  IPnoScanEvent
  IScanEvent
  ISendMgmtFrameEvent
  IWifiScannerImpl
  IWificond
  IWificondEventCallback
)

for name in "${AIDL_IFACES[@]}"; do
  "$AIDL_CPP" -I"$WIFICOND_DIR/aidl" \
    "$WIFICOND_DIR/aidl/android/net/wifi/nl80211/${name}.aidl" \
    "$GEN/hdr" \
    "$GEN/src/${name}.cpp" || true
done

FLAGS=(
  --target=aarch64-linux-android34
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter
  -fno-rtti -fno-exceptions -nostdinc++
  -I"$GEN/hdr"
  -I"$HADK/system/connectivity"
  -I"$WIFICOND_DIR"
  -I"$WIFICOND_DIR/include"
  -I"$HADK/hardware/interfaces/wifi/netlinkinterceptor/libnlinterceptor/include"
  -I"$HADK/frameworks/native/libs/binder/include"
  -I"$HADK/system/core/libutils/include"
  -I"$HADK/system/core/libsystem/include"
  -I"$HADK/system/core/libcutils/include"
  -I"$HADK/system/logging/liblog/include"
  -I"$HADK/system/libbase/include"
  -I"$HADK/external/libcxx/include"
  -I"$HADK/external/libcxxabi/include"
  -I"$HADK/bionic/libc/include"
  -I"$HADK/bionic/libc/kernel/uapi"
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64"
  -I"$HADK/bionic/libc/kernel/android/uapi"
)

OBJS=()
for src in "$GEN/src/"*.cpp; do
  [ -s "$src" ] || continue
  base="$(basename "$src" .cpp)"
  "$CLANG" "${FLAGS[@]}" -c "$src" -o "$OBJ/aidl_${base}.o"
  OBJS+=("$OBJ/aidl_${base}.o")
done

for psrc in \
  "$WIFICOND_DIR/scanning/scan_result.cpp" \
  "$WIFICOND_DIR/scanning/radio_chain_info.cpp" \
  "$WIFICOND_DIR/scanning/channel_settings.cpp" \
  "$WIFICOND_DIR/scanning/hidden_network.cpp" \
  "$WIFICOND_DIR/scanning/single_scan_settings.cpp" \
  "$WIFICOND_DIR/scanning/pno_network.cpp" \
  "$WIFICOND_DIR/scanning/pno_settings.cpp" \
  "$WIFICOND_DIR/client/native_wifi_client.cpp" \
  "$WIFICOND_DIR/device_wiphy_capabilities.cpp"; do
  [ -f "$psrc" ] || continue
  base="$(basename "$psrc" .cpp)"
  "$CLANG" "${FLAGS[@]}" -c "$psrc" -o "$OBJ/parc_${base}.o"
  OBJS+=("$OBJ/parc_${base}.o")
done

"$CLANG" "${FLAGS[@]}" -c "$DIR/hybrisdroid_wifinl80211.cpp" -o "$OBJ/main.o"
OBJS+=("$OBJ/main.o")

"$CLANG" --target=aarch64-linux-android34 -nostdlib -nostdlib++ \
  "$CRT_OBJ" "${OBJS[@]}" \
  -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  -lbinder -lutils -lcutils -llog -lbase -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END" \
  -Wl,-dynamic-linker=/system/bin/linker64 -Wl,-rpath-link="$SYSROOT" \
  -o "$DIR/hybrisdroid-wifinl80211"

chmod 755 "$DIR/hybrisdroid-wifinl80211"
ls -lh "$DIR/hybrisdroid-wifinl80211"
