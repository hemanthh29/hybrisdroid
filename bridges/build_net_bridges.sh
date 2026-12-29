#!/usr/bin/env bash
# Rebuild hybrisdroid-netd and hybrisdroid-dnsresolver against HADK AIDL sources.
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

COMMON_FLAGS=(
  --target=aarch64-linux-android34
  -std=c++17 -O2 -Wno-deprecated-declarations -Wno-unused-parameter
  -fno-rtti -fno-exceptions -nostdinc++ -nostdlib -nostdlib++
  -I"$HADK/external/libcxx/include"
  -I"$HADK/external/libcxxabi/include"
  -I"$HADK/bionic/libc/include"
  -I"$HADK/bionic/libc/kernel/uapi"
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64"
  -I"$HADK/bionic/libc/kernel/android/scsi"
  -I"$HADK/bionic/libc/kernel/android/uapi"
  -I"$HADK/frameworks/native/libs/binder/include"
  -I"$HADK/frameworks/native/libs/binder/ndk/include_cpp"
  -I"$HADK/system/core/libutils/include"
  -I"$HADK/system/core/libsystem/include"
  -I"$HADK/system/core/libcutils/include"
  -I"$HADK/system/logging/liblog/include"
  -I"$HADK/system/libbase/include"
)

LINK_FLAGS=(
  "$CRT_OBJ" -L"$SYSROOT" -L"$SYSROOT/bootstrap"
  -lbinder -lutils -lcutils -llog -lbase -lc++ -lc -lm -ldl "$RT_LIB" "$CRT_END"
  -Wl,-dynamic-linker=/system/bin/linker64 -Wl,-rpath-link="$SYSROOT"
)

# 1. hybrisdroid-netd
NETD_INC="$HADK/packages/modules/Connectivity/staticlibs/netd/binder"
NETD_GEN="$TMP/netd_gen"
NETD_HDR="$TMP/netd_hdr"
mkdir -p "$NETD_GEN" "$NETD_HDR"
"$AIDL" --lang=cpp -I"$NETD_INC" -h"$NETD_HDR" -o"$NETD_GEN" \
  $(find "$NETD_INC" -name "*.aidl")
"$CLANG" "${COMMON_FLAGS[@]}" -I"$NETD_HDR" \
  "$DIR/hybrisdroid_netd.cpp" $(find "$NETD_GEN" -name "*.cpp") \
  -o "$DIR/hybrisdroid-netd" "${LINK_FLAGS[@]}"
echo "Built $DIR/hybrisdroid-netd"

# 2. hybrisdroid-dnsresolver
DNS_INC="$HADK/packages/modules/DnsResolver/binder"
EL_INC="$HADK/system/netd/server/binder"
DNS_GEN="$TMP/dns_gen"
DNS_HDR="$TMP/dns_hdr"
mkdir -p "$DNS_GEN" "$DNS_HDR"
"$AIDL" --lang=cpp -I"$DNS_INC" -I"$NETD_INC" -I"$EL_INC" -h"$DNS_HDR" -o"$DNS_GEN" \
  $(find "$DNS_INC" -name "*.aidl") \
  "$NETD_INC/android/net/metrics/INetdEventListener.aidl"
"$CLANG" "${COMMON_FLAGS[@]}" -I"$DNS_HDR" \
  "$DIR/hybrisdroid_dnsresolver.cpp" $(find "$DNS_GEN" -name "*.cpp") \
  -o "$DIR/hybrisdroid-dnsresolver" "${LINK_FLAGS[@]}"
echo "Built $DIR/hybrisdroid-dnsresolver"
