/*
 * HybrisDroid Pure-Software IKeymasterDevice@4.0 Bridge (Chapter 3)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Provides android.hardware.keymaster@4.0::IKeymasterDevice/default backed by
 * BoringSSL in pure software inside the isolated container so keystore2 and
 * LockSettingsService complete Android 14 boot without accessing host QSEE/TEE.
 */

#define LOG_TAG "hybrisdroid-keymaster"

#include <android/hardware/keymaster/4.0/IKeymasterDevice.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>
#include <openssl/aead.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <stdint.h>
#include <string.h>

#include <map>
#include <mutex>
#include <vector>

using android::hardware::hidl_string;
using android::hardware::hidl_vec;
using android::hardware::Return;
using android::hardware::Void;
using android::hardware::keymaster::V4_0::Algorithm;
using android::hardware::keymaster::V4_0::BlockMode;
using android::hardware::keymaster::V4_0::ErrorCode;
using android::hardware::keymaster::V4_0::HardwareAuthToken;
using android::hardware::keymaster::V4_0::HmacSharingParameters;
using android::hardware::keymaster::V4_0::IKeymasterDevice;
using android::hardware::keymaster::V4_0::KeyCharacteristics;
using android::hardware::keymaster::V4_0::KeyFormat;
using android::hardware::keymaster::V4_0::KeyOrigin;
using android::hardware::keymaster::V4_0::KeyParameter;
using android::hardware::keymaster::V4_0::KeyPurpose;
using android::hardware::keymaster::V4_0::SecurityLevel;
using android::hardware::keymaster::V4_0::Tag;
using android::hardware::keymaster::V4_0::VerificationToken;

namespace {

constexpr uint32_t kBlobMagic = 0x48444B4D;  // "HDKM"

struct KeyBlobHeader {
    uint32_t magic;
    uint32_t algorithm;
    uint32_t key_len;
    uint32_t num_params;
};

struct OpState {
    KeyPurpose purpose;
    Algorithm algorithm;
    BlockMode block_mode;
    uint32_t mac_length_bytes;
    std::vector<uint8_t> key;
    std::vector<uint8_t> nonce;
    std::vector<uint8_t> aad;
    std::vector<uint8_t> input;
};

static KeyParameter MakeEnumParam(Tag tag, uint32_t val) {
    KeyParameter p{};
    p.tag = tag;
    p.f.integer = val;
    return p;
}

static KeyParameter MakeIntParam(Tag tag, uint32_t val) {
    KeyParameter p{};
    p.tag = tag;
    p.f.integer = val;
    return p;
}

static std::vector<uint8_t> SerializeBlob(Algorithm alg, const std::vector<uint8_t>& key,
                                          const hidl_vec<KeyParameter>& params) {
    KeyBlobHeader hdr{kBlobMagic, static_cast<uint32_t>(alg),
                      static_cast<uint32_t>(key.size()),
                      static_cast<uint32_t>(params.size())};
    std::vector<uint8_t> out(sizeof(hdr) + key.size() + params.size() * sizeof(KeyParameter));
    size_t off = 0;
    memcpy(out.data() + off, &hdr, sizeof(hdr));
    off += sizeof(hdr);
    if (!key.empty()) {
        memcpy(out.data() + off, key.data(), key.size());
        off += key.size();
    }
    for (size_t i = 0; i < params.size(); ++i) {
        KeyParameter p{};
        p.tag = params[i].tag;
        p.f = params[i].f;
        memcpy(out.data() + off, &p, sizeof(p));
        off += sizeof(p);
    }
    return out;
}

static bool ParseBlob(const hidl_vec<uint8_t>& blob, Algorithm* alg, std::vector<uint8_t>* key,
                      std::vector<KeyParameter>* params) {
    if (blob.size() < sizeof(KeyBlobHeader)) return false;
    KeyBlobHeader hdr{};
    memcpy(&hdr, blob.data(), sizeof(hdr));
    if (hdr.magic != kBlobMagic) return false;
    size_t expected = sizeof(hdr) + hdr.key_len + static_cast<size_t>(hdr.num_params) * sizeof(KeyParameter);
    if (blob.size() < expected) return false;
    *alg = static_cast<Algorithm>(hdr.algorithm);
    size_t off = sizeof(hdr);
    key->assign(blob.data() + off, blob.data() + off + hdr.key_len);
    off += hdr.key_len;
    params->resize(hdr.num_params);
    for (uint32_t i = 0; i < hdr.num_params; ++i) {
        KeyParameter p{};
        memcpy(&p, blob.data() + off, sizeof(p));
        (*params)[i] = p;
        off += sizeof(p);
    }
    return true;
}

static KeyCharacteristics BuildCharacteristics(Algorithm alg, uint32_t key_bits,
                                               const std::vector<KeyParameter>& in_params,
                                               KeyOrigin origin) {
    KeyCharacteristics kc{};
    std::vector<KeyParameter> sw;
    sw.push_back(MakeEnumParam(Tag::ALGORITHM, static_cast<uint32_t>(alg)));
    sw.push_back(MakeIntParam(Tag::KEY_SIZE, key_bits));
    sw.push_back(MakeEnumParam(Tag::ORIGIN, static_cast<uint32_t>(origin)));
    for (const auto& p : in_params) {
        if (p.tag == Tag::ALGORITHM || p.tag == Tag::KEY_SIZE || p.tag == Tag::ORIGIN ||
            p.tag == Tag::INCLUDE_UNIQUE_ID || p.tag == Tag::ROLLBACK_RESISTANCE) {
            continue;
        }
        sw.push_back(p);
    }
    kc.softwareEnforced = sw;
    return kc;
}

static bool HasTag(const hidl_vec<KeyParameter>& params, Tag tag) {
    for (size_t i = 0; i < params.size(); ++i) {
        if (params[i].tag == tag) return true;
    }
    return false;
}

static Algorithm GetAlgorithm(const std::vector<KeyParameter>& params) {
    for (const auto& p : params) {
        if (p.tag == Tag::ALGORITHM) return static_cast<Algorithm>(p.f.algorithm);
    }
    return Algorithm::AES;
}

static uint32_t GetUintTag(const std::vector<KeyParameter>& params, Tag tag, uint32_t def) {
    for (const auto& p : params) {
        if (p.tag == tag) return p.f.integer;
    }
    return def;
}

static BlockMode GetBlockMode(const std::vector<KeyParameter>& params) {
    for (const auto& p : params) {
        if (p.tag == Tag::BLOCK_MODE) return static_cast<BlockMode>(p.f.blockMode);
    }
    return BlockMode::GCM;
}

class HybrisDroidKeymaster final : public IKeymasterDevice {
   public:
    HybrisDroidKeymaster() {
        RAND_bytes(hmac_nonce_, sizeof(hmac_nonce_));
        memset(hmac_key_, 0x42, sizeof(hmac_key_));
    }

    Return<void> getHardwareInfo(getHardwareInfo_cb _hidl_cb) override {
        _hidl_cb(SecurityLevel::SOFTWARE, hidl_string("HybrisDroid SoftKM"),
                 hidl_string("HybrisDroid"));
        return Void();
    }

    Return<void> getHmacSharingParameters(getHmacSharingParameters_cb _hidl_cb) override {
        HmacSharingParameters params{};
        memcpy(params.nonce.data(), hmac_nonce_, sizeof(hmac_nonce_));
        _hidl_cb(ErrorCode::OK, params);
        return Void();
    }

    Return<void> computeSharedHmac(const hidl_vec<HmacSharingParameters>& /*params*/,
                                   computeSharedHmac_cb _hidl_cb) override {
        uint8_t digest[SHA256_DIGEST_LENGTH]{};
        unsigned int len = 0;
        const char* msg = "hybrisdroid-hmac-check";
        HMAC(EVP_sha256(), hmac_key_, sizeof(hmac_key_),
             reinterpret_cast<const uint8_t*>(msg), strlen(msg), digest, &len);
        hidl_vec<uint8_t> out;
        out.setToExternal(digest, len);
        _hidl_cb(ErrorCode::OK, out);
        return Void();
    }

    Return<void> verifyAuthorization(uint64_t /*operationHandle*/,
                                     const hidl_vec<KeyParameter>& /*parametersToVerify*/,
                                     const HardwareAuthToken& /*authToken*/,
                                     verifyAuthorization_cb _hidl_cb) override {
        android::hardware::keymaster::V4_0::VerificationToken tok{};
        _hidl_cb(ErrorCode::OK, tok);
        return Void();
    }

    Return<ErrorCode> addRngEntropy(const hidl_vec<uint8_t>& /*data*/) override {
        return ErrorCode::OK;
    }

    Return<void> generateKey(const hidl_vec<KeyParameter>& keyParams,
                             generateKey_cb _hidl_cb) override {
        if (HasTag(keyParams, Tag::ROLLBACK_RESISTANCE)) {
            _hidl_cb(ErrorCode::ROLLBACK_RESISTANCE_UNAVAILABLE, {}, {});
            return Void();
        }
        std::vector<KeyParameter> pv(keyParams.begin(), keyParams.end());
        Algorithm alg = GetAlgorithm(pv);
        uint32_t key_bits = GetUintTag(pv, Tag::KEY_SIZE, alg == Algorithm::AES ? 256 : 256);
        std::vector<uint8_t> key((key_bits + 7) / 8);
        if (!key.empty()) RAND_bytes(key.data(), key.size());
        auto raw_blob = SerializeBlob(alg, key, keyParams);
        hidl_vec<uint8_t> out_blob;
        out_blob.setToExternal(raw_blob.data(), raw_blob.size());
        _hidl_cb(ErrorCode::OK, out_blob,
                 BuildCharacteristics(alg, key_bits, pv, KeyOrigin::GENERATED));
        return Void();
    }

    Return<void> importKey(const hidl_vec<KeyParameter>& keyParams, KeyFormat keyFormat,
                           const hidl_vec<uint8_t>& keyData, importKey_cb _hidl_cb) override {
        if (HasTag(keyParams, Tag::ROLLBACK_RESISTANCE)) {
            _hidl_cb(ErrorCode::ROLLBACK_RESISTANCE_UNAVAILABLE, {}, {});
            return Void();
        }
        (void)keyFormat;
        std::vector<KeyParameter> pv(keyParams.begin(), keyParams.end());
        Algorithm alg = GetAlgorithm(pv);
        std::vector<uint8_t> key(keyData.begin(), keyData.end());
        uint32_t key_bits = GetUintTag(pv, Tag::KEY_SIZE, static_cast<uint32_t>(key.size() * 8));
        auto raw_blob = SerializeBlob(alg, key, keyParams);
        hidl_vec<uint8_t> out_blob;
        out_blob.setToExternal(raw_blob.data(), raw_blob.size());
        _hidl_cb(ErrorCode::OK, out_blob,
                 BuildCharacteristics(alg, key_bits, pv, KeyOrigin::IMPORTED));
        return Void();
    }

    Return<void> importWrappedKey(const hidl_vec<uint8_t>& /*wrappedKeyData*/,
                                  const hidl_vec<uint8_t>& /*wrappingKeyBlob*/,
                                  const hidl_vec<uint8_t>& /*maskingKey*/,
                                  const hidl_vec<KeyParameter>& /*unwrappingParams*/,
                                  uint64_t /*passwordSid*/, uint64_t /*biometricSid*/,
                                  importWrappedKey_cb _hidl_cb) override {
        _hidl_cb(ErrorCode::UNIMPLEMENTED, {}, {});
        return Void();
    }

    Return<void> getKeyCharacteristics(const hidl_vec<uint8_t>& keyBlob,
                                       const hidl_vec<uint8_t>& /*clientId*/,
                                       const hidl_vec<uint8_t>& /*appData*/,
                                       getKeyCharacteristics_cb _hidl_cb) override {
        Algorithm alg;
        std::vector<uint8_t> key;
        std::vector<KeyParameter> params;
        if (!ParseBlob(keyBlob, &alg, &key, &params)) {
            _hidl_cb(ErrorCode::INVALID_KEY_BLOB, {});
            return Void();
        }
        uint32_t key_bits = GetUintTag(params, Tag::KEY_SIZE, static_cast<uint32_t>(key.size() * 8));
        _hidl_cb(ErrorCode::OK, BuildCharacteristics(alg, key_bits, params, KeyOrigin::IMPORTED));
        return Void();
    }

    Return<void> exportKey(KeyFormat /*keyFormat*/, const hidl_vec<uint8_t>& /*keyBlob*/,
                           const hidl_vec<uint8_t>& /*clientId*/,
                           const hidl_vec<uint8_t>& /*appData*/, exportKey_cb _hidl_cb) override {
        _hidl_cb(ErrorCode::UNSUPPORTED_KEY_FORMAT, {});
        return Void();
    }

    Return<void> attestKey(const hidl_vec<uint8_t>& /*keyToAttest*/,
                           const hidl_vec<KeyParameter>& /*attestParams*/,
                           attestKey_cb _hidl_cb) override {
        _hidl_cb(ErrorCode::UNIMPLEMENTED, {});
        return Void();
    }

    Return<void> upgradeKey(const hidl_vec<uint8_t>& keyBlobToUpgrade,
                            const hidl_vec<KeyParameter>& /*upgradeParams*/,
                            upgradeKey_cb _hidl_cb) override {
        _hidl_cb(ErrorCode::OK, keyBlobToUpgrade);
        return Void();
    }

    Return<ErrorCode> deleteKey(const hidl_vec<uint8_t>& /*keyBlob*/) override {
        return ErrorCode::OK;
    }

    Return<ErrorCode> deleteAllKeys() override { return ErrorCode::OK; }

    Return<ErrorCode> destroyAttestationIds() override { return ErrorCode::OK; }

    Return<void> begin(KeyPurpose purpose, const hidl_vec<uint8_t>& keyBlob,
                       const hidl_vec<KeyParameter>& inParams,
                       const HardwareAuthToken& /*authToken*/, begin_cb _hidl_cb) override {
        Algorithm alg;
        std::vector<uint8_t> key;
        std::vector<KeyParameter> params;
        if (!ParseBlob(keyBlob, &alg, &key, &params)) {
            _hidl_cb(ErrorCode::INVALID_KEY_BLOB, {}, 0);
            return Void();
        }
        std::vector<KeyParameter> inv(inParams.begin(), inParams.end());
        OpState op{};
        op.purpose = purpose;
        op.algorithm = alg;
        op.block_mode = GetBlockMode(inv);
        op.mac_length_bytes = GetUintTag(inv, Tag::MAC_LENGTH, 128) / 8;
        op.key = std::move(key);

        hidl_vec<KeyParameter> out_params;
        bool has_nonce = false;
        for (const auto& p : inv) {
            if (p.tag == Tag::NONCE) {
                op.nonce.assign(p.blob.begin(), p.blob.end());
                has_nonce = true;
            }
        }
        if (alg == Algorithm::AES && op.block_mode == BlockMode::GCM &&
            purpose == KeyPurpose::ENCRYPT && !has_nonce) {
            op.nonce.resize(12);
            RAND_bytes(op.nonce.data(), op.nonce.size());
            out_params.resize(1);
            out_params[0].tag = Tag::NONCE;
            out_params[0].blob.setToExternal(op.nonce.data(), op.nonce.size());
        }

        uint64_t handle = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            handle = next_handle_++;
            ops_[handle] = std::move(op);
        }
        _hidl_cb(ErrorCode::OK, out_params, handle);
        return Void();
    }

    Return<void> update(uint64_t operationHandle, const hidl_vec<KeyParameter>& inParams,
                        const hidl_vec<uint8_t>& input,
                        const HardwareAuthToken& /*authToken*/,
                        const VerificationToken& /*verificationToken*/,
                        update_cb _hidl_cb) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = ops_.find(operationHandle);
        if (it == ops_.end()) {
            _hidl_cb(ErrorCode::INVALID_OPERATION_HANDLE, 0, {}, {});
            return Void();
        }
        for (size_t i = 0; i < inParams.size(); ++i) {
            if (inParams[i].tag == Tag::ASSOCIATED_DATA) {
                it->second.aad.insert(it->second.aad.end(),
                                      inParams[i].blob.begin(), inParams[i].blob.end());
            }
        }
        it->second.input.insert(it->second.input.end(), input.begin(), input.end());
        _hidl_cb(ErrorCode::OK, static_cast<uint32_t>(input.size()), {}, {});
        return Void();
    }

    Return<void> finish(uint64_t operationHandle, const hidl_vec<KeyParameter>& inParams,
                        const hidl_vec<uint8_t>& input, const hidl_vec<uint8_t>& /*signature*/,
                        const HardwareAuthToken& /*authToken*/,
                        const VerificationToken& /*verificationToken*/,
                        finish_cb _hidl_cb) override {
        OpState op{};
        {
            std::lock_guard<std::mutex> lock(mu_);
            auto it = ops_.find(operationHandle);
            if (it == ops_.end()) {
                _hidl_cb(ErrorCode::INVALID_OPERATION_HANDLE, {}, {});
                return Void();
            }
            op = std::move(it->second);
            ops_.erase(it);
        }
        for (size_t i = 0; i < inParams.size(); ++i) {
            if (inParams[i].tag == Tag::ASSOCIATED_DATA) {
                op.aad.insert(op.aad.end(), inParams[i].blob.begin(), inParams[i].blob.end());
            }
        }
        op.input.insert(op.input.end(), input.begin(), input.end());

        std::vector<uint8_t> output;
        if (op.algorithm == Algorithm::AES && op.block_mode == BlockMode::GCM) {
            const EVP_AEAD* aead = (op.key.size() == 16) ? EVP_aead_aes_128_gcm()
                                                         : EVP_aead_aes_256_gcm();
            EVP_AEAD_CTX ctx;
            if (!EVP_AEAD_CTX_init(&ctx, aead, op.key.data(), op.key.size(),
                                   op.mac_length_bytes, nullptr)) {
                _hidl_cb(ErrorCode::UNKNOWN_ERROR, {}, {});
                return Void();
            }
            output.resize(op.input.size() + op.mac_length_bytes);
            size_t out_len = 0;
            int ok = 0;
            if (op.purpose == KeyPurpose::ENCRYPT) {
                ok = EVP_AEAD_CTX_seal(&ctx, output.data(), &out_len, output.size(),
                                       op.nonce.data(), op.nonce.size(),
                                       op.input.data(), op.input.size(),
                                       op.aad.data(), op.aad.size());
            } else {
                ok = EVP_AEAD_CTX_open(&ctx, output.data(), &out_len, output.size(),
                                       op.nonce.data(), op.nonce.size(),
                                       op.input.data(), op.input.size(),
                                       op.aad.data(), op.aad.size());
            }
            EVP_AEAD_CTX_cleanup(&ctx);
            if (!ok) {
                _hidl_cb(ErrorCode::VERIFICATION_FAILED, {}, {});
                return Void();
            }
            output.resize(out_len);
            hidl_vec<uint8_t> out_vec;
            out_vec.setToExternal(output.data(), output.size());
            _hidl_cb(ErrorCode::OK, {}, out_vec);
            return Void();
        }
        _hidl_cb(ErrorCode::UNSUPPORTED_ALGORITHM, {}, {});
        return Void();
    }

    Return<ErrorCode> abort(uint64_t operationHandle) override {
        std::lock_guard<std::mutex> lock(mu_);
        ops_.erase(operationHandle);
        return ErrorCode::OK;
    }

   private:
    std::mutex mu_;
    uint64_t next_handle_ = 1;
    std::map<uint64_t, OpState> ops_;
    uint8_t hmac_nonce_[32]{};
    uint8_t hmac_key_[32]{};
};

}  // namespace

int main() {
    android::hardware::configureRpcThreadpool(2, true /* callerWillJoin */);

    android::sp<IKeymasterDevice> km = new HybrisDroidKeymaster();
    if (km->registerAsService() != android::NO_ERROR) {
        ALOGE("Failed to register android.hardware.keymaster@4.0::IKeymasterDevice/default");
        return 1;
    }

    ALOGI("Registered pure-software 'android.hardware.keymaster@4.0::IKeymasterDevice/default'");
    android::hardware::joinRpcThreadpool();
    return 0;
}
