#!/usr/bin/env bash
# Build AOSP's maintained software Keymaster 4.0 service (PureSoftKeymasterContext
# + AndroidKeymaster4Device) directly against HADK prebuilt Android 14 libs.
set -euo pipefail

HADK="${HADK:-/home/perry/Sailfish_OS/hadk}"
CLANG="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang++"
CLANG_C="$HADK/prebuilts/clang/host/linux-x86/clang-r510928/bin/clang"
SYSROOT="$HADK/out/target/product/luigi/system/lib64"
CRT_OBJ="$HADK/out/soong/.intermediates/bionic/libc/crtbegin_dynamic/android_arm64_armv8-a/crtbegin_dynamic.o"
CRT_END="$HADK/out/soong/.intermediates/bionic/libc/crtend_android/android_arm64_armv8-a/crtend_android.o"
HIDL_GEN="$HADK/out/host/linux-x86/obj/EXECUTABLES/hidl-gen_intermediates/hidl-gen"
OUT_DIR="/home/perry/Sailfish_OS/hybrisdroid/bridges"
OBJ_DIR="/tmp/aosp_softkm_obj"
GEN_DIR="/tmp/aosp_softkm_gen"

rm -rf "$OBJ_DIR" "$GEN_DIR"
mkdir -p "$OBJ_DIR" "$GEN_DIR"

# Generate android.hardware.keymaster@4.0 HIDL headers & sources
"$HIDL_GEN" -o "$GEN_DIR" -Lc++-headers \
  -randroid.hardware:"$HADK/hardware/interfaces" \
  -randroid.hidl:"$HADK/system/libhidl/transport" \
  android.hardware.keymaster@4.0
"$HIDL_GEN" -o "$GEN_DIR" -Lc++-sources \
  -randroid.hardware:"$HADK/hardware/interfaces" \
  -randroid.hidl:"$HADK/system/libhidl/transport" \
  android.hardware.keymaster@4.0

KM="$HADK/system/keymaster"
COMMON_FLAGS=(
  --target=aarch64-linux-android34
  -O2 -Wall -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers
  -fPIC -DHAVE_SYS_UIO_H -DNDEBUG
  -I"$GEN_DIR"
  -I"$KM/include"
  -I"$KM/ng/include"
  -I"$KM"
  -I"$HADK/system/libcppbor/include"
  -I"$HADK/system/libcppbor/include/cppbor"
  -I"$HADK/system/keymaster/include"
  -I"$HADK/hardware/interfaces/keymaster/4.0/support/include"
  -I"$HADK/hardware/libhardware/include"
  -I"$HADK/hardware/libhardware/include_all"
  -I"$HADK/external/boringssl/src/include"
  -I"$HADK/external/libcxx/include"
  -I"$HADK/system/libfmq/base"
  -I"$HADK/system/libhidl/base/include"
  -I"$HADK/system/libhidl/transport/include"
  -I"$HADK/system/libhidl/transport/base/1.0/default"
  -I"$HADK/out/soong/.intermediates/system/libhidl/transport/base/1.0/android.hidl.base@1.0_genc++_headers/gen"
  -I"$HADK/out/soong/.intermediates/system/libhidl/transport/manager/1.0/android.hidl.manager@1.0_genc++_headers/gen"
  -I"$HADK/system/libhwbinder/include"
  -I"$HADK/system/core/libutils/include"
  -I"$HADK/system/core/libsystem/include"
  -I"$HADK/system/core/libcutils/include"
  -I"$HADK/system/libbase/include"
  -I"$HADK/system/logging/liblog/include"
  -I"$HADK/system/core/libkeyutils/include"
  -I"$HADK/bionic/libc/include"
  -I"$HADK/bionic/libc/arch-arm64/include"
  -I"$HADK/bionic/libc/kernel/uapi"
  -I"$HADK/bionic/libc/kernel/uapi/asm-arm64"
  -I"$HADK/bionic/libc/kernel/android/uapi"
  -I"$HADK/prebuilts/clang/host/linux-x86/clang-r510928/lib/clang/18/include"
)

CXX_FLAGS=("${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -fno-exceptions -nostdinc++)
C_FLAGS=("${COMMON_FLAGS[@]}" -std=c11)

SRCS=(
  # libcppbor
  "$HADK/system/libcppbor/src/cppbor.cpp"
  "$HADK/system/libcppbor/src/cppbor_parse.cpp"
  # cppcose
  "$KM/cppcose/cppcose.cpp"
  # libkeymaster_portable
  "$KM/android_keymaster/android_keymaster.cpp"
  "$KM/android_keymaster/android_keymaster_messages.cpp"
  "$KM/android_keymaster/android_keymaster_utils.cpp"
  "$KM/android_keymaster/authorization_set.cpp"
  "$KM/android_keymaster/keymaster_enforcement.cpp"
  "$KM/android_keymaster/keymaster_tags.cpp"
  "$KM/android_keymaster/logger.cpp"
  "$KM/android_keymaster/operation.cpp"
  "$KM/android_keymaster/operation_table.cpp"
  "$KM/android_keymaster/pure_soft_secure_key_storage.cpp"
  "$KM/android_keymaster/remote_provisioning_utils.cpp"
  "$KM/android_keymaster/serializable.cpp"
  "$KM/key_blob_utils/auth_encrypted_key_blob.cpp"
  "$KM/key_blob_utils/integrity_assured_key_blob.cpp"
  "$KM/key_blob_utils/ocb_utils.cpp"
  "$KM/key_blob_utils/software_keyblobs.cpp"
  "$KM/km_openssl/aes_key.cpp"
  "$KM/km_openssl/aes_operation.cpp"
  "$KM/km_openssl/asymmetric_key.cpp"
  "$KM/km_openssl/asymmetric_key_factory.cpp"
  "$KM/km_openssl/attestation_record.cpp"
  "$KM/km_openssl/attestation_utils.cpp"
  "$KM/km_openssl/block_cipher_operation.cpp"
  "$KM/km_openssl/certificate_utils.cpp"
  "$KM/km_openssl/ckdf.cpp"
  "$KM/km_openssl/curve25519_key.cpp"
  "$KM/km_openssl/ec_key.cpp"
  "$KM/km_openssl/ec_key_factory.cpp"
  "$KM/km_openssl/ecdh_operation.cpp"
  "$KM/km_openssl/ecdsa_operation.cpp"
  "$KM/km_openssl/ecies_kem.cpp"
  "$KM/km_openssl/hkdf.cpp"
  "$KM/km_openssl/hmac.cpp"
  "$KM/km_openssl/hmac_key.cpp"
  "$KM/km_openssl/hmac_operation.cpp"
  "$KM/km_openssl/iso18033kdf.cpp"
  "$KM/km_openssl/kdf.cpp"
  "$KM/km_openssl/nist_curve_key_exchange.cpp"
  "$KM/km_openssl/openssl_err.cpp"
  "$KM/km_openssl/openssl_utils.cpp"
  "$KM/km_openssl/rsa_key.cpp"
  "$KM/km_openssl/rsa_key_factory.cpp"
  "$KM/km_openssl/rsa_operation.cpp"
  "$KM/km_openssl/software_random_source.cpp"
  "$KM/km_openssl/symmetric_key.cpp"
  "$KM/km_openssl/triple_des_key.cpp"
  "$KM/km_openssl/triple_des_operation.cpp"
  "$KM/km_openssl/wrapped_key.cpp"
  # libsoft_attestation_cert
  "$KM/contexts/soft_attestation_cert.cpp"
  # libpuresoftkeymasterdevice
  "$KM/android_keymaster/keymaster_configuration.cpp"
  "$KM/contexts/soft_attestation_context.cpp"
  "$KM/contexts/pure_soft_keymaster_context.cpp"
  "$KM/contexts/pure_soft_remote_provisioning_context.cpp"
  "$KM/contexts/soft_keymaster_logger.cpp"
  "$KM/km_openssl/soft_keymaster_enforcement.cpp"
  # libkeymaster4 (ng)
  "$KM/ng/AndroidKeymaster4Device.cpp"
  "$HADK/hardware/interfaces/keymaster/4.0/support/keymaster_utils.cpp"
  # HIDL generated
  "$GEN_DIR/android/hardware/keymaster/4.0/KeymasterDeviceAll.cpp"
  "$GEN_DIR/android/hardware/keymaster/4.0/types.cpp"
  # Official AOSP Keymaster 4.0 default service entrypoint
  "$HADK/hardware/interfaces/keymaster/4.0/default/service.cpp"
)

echo "Compiling ${#SRCS[@]} C++ files + ocb.c in parallel..."
OBJS=()
# Compile C file
"$CLANG_C" "${C_FLAGS[@]}" -c "$KM/key_blob_utils/ocb.c" -o "$OBJ_DIR/ocb.o"
OBJS+=("$OBJ_DIR/ocb.o")

PIDS=()
for src in "${SRCS[@]}"; do
  base=$(echo "$src" | tr '/' '_' | sed 's/\.cpp$/.o/')
  obj="$OBJ_DIR/$base"
  OBJS+=("$obj")
  "$CLANG" "${CXX_FLAGS[@]}" -c "$src" -o "$obj" &
  PIDS+=($!)
  # Throttle to 8 parallel jobs
  if [ "${#PIDS[@]}" -ge 8 ]; then
    wait "${PIDS[0]}"
    PIDS=("${PIDS[@]:1}")
  fi
done
for pid in "${PIDS[@]}"; do
  wait "$pid"
done

echo "Linking hybrisdroid-keymaster..."
"$CLANG" --target=aarch64-linux-android34 \
  -nostdlib -nostdlib++ \
  -Wl,-dynamic-linker,/system/bin/linker64 \
  -Wl,-rpath-link,"$SYSROOT" \
  "$CRT_OBJ" \
  "${OBJS[@]}" \
  "$CRT_END" \
  -L"$SYSROOT" -L"$SYSROOT/bootstrap" \
  -lhidlbase -lcrypto -lbase -lutils -lcutils -llog -lc++ -lc -lm -ldl \
  -o "$OUT_DIR/hybrisdroid-keymaster"

chmod 755 "$OUT_DIR/hybrisdroid-keymaster"
ls -lh "$OUT_DIR/hybrisdroid-keymaster"
echo "DONE: built AOSP PureSoftKeymasterContext + AndroidKeymaster4Device"
