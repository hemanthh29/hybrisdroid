// HybrisDroid software key-blob AES-256-GCM wrapping helper (Chapter 7).
//
// Wraps AOSP PureSoftKeymasterContext integrity-assured blobs with AES-256-GCM
// using a per-install 32-byte key stored at /data/misc/keystore/.hybrisdroid_wrap_key
// (0600, keystore:keystore).
//
// Security note: A locally stored wrapping key protects against casual raw-blob
// disclosure (e.g., plaintext key material sitting in keystore sqlite rows),
// NOT against a compromised host or container root. Sailfish OS /home disk
// encryption remains the primary at-rest confidentiality boundary.
// SecurityLevel remains honestly reported as SOFTWARE (no TEE/StrongBox claim).

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/aead.h>
#include <openssl/rand.h>

#include <keymaster/android_keymaster_utils.h>
#include <keymaster/key_blob_utils/integrity_assured_key_blob.h>
#include <keymaster/logger.h>

namespace keymaster {

namespace {

constexpr char kWrapKeyPath[] = "/data/misc/keystore/.hybrisdroid_wrap_key";
constexpr uint8_t kMagic[5] = {'H', 'D', 'K', 'M', '1'};
constexpr size_t kKeyLen = 32;
constexpr size_t kNonceLen = 12;
constexpr size_t kTagLen = 16;

bool ReadExact(int fd, uint8_t* buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = read(fd, buf + off, len - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        off += static_cast<size_t>(n);
    }
    return true;
}

bool WriteExact(int fd, const uint8_t* buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        off += static_cast<size_t>(n);
    }
    return true;
}

bool LoadOrCreateWrapKey(uint8_t key_out[kKeyLen]) {
    int fd = open(kWrapKeyPath, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        bool ok = ReadExact(fd, key_out, kKeyLen);
        close(fd);
        if (ok) return true;
    }

    if (RAND_bytes(key_out, kKeyLen) != 1) {
        LOG_E("hybrisdroid-keymaster: RAND_bytes failed");
        return false;
    }

    // Create atomically with mode 0600 (owned by keystore:keystore uid=1017).
    char tmp_path[sizeof(kWrapKeyPath) + 16];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%d", kWrapKeyPath, static_cast<int>(getpid()));
    fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        LOG_E("hybrisdroid-keymaster: open %s failed: %d", tmp_path, errno);
        return false;
    }
    bool ok = WriteExact(fd, key_out, kKeyLen);
    fsync(fd);
    close(fd);
    if (!ok || rename(tmp_path, kWrapKeyPath) != 0) {
        unlink(tmp_path);
        return false;
    }
    chmod(kWrapKeyPath, 0600);
    LOG_I("hybrisdroid-keymaster: initialized AES-256-GCM wrapping key at %s", kWrapKeyPath);
    return true;
}

}  // namespace

keymaster_error_t HybrisDroidSealKeyBlob(const KeymasterKeyBlob& plaintext,
                                         KeymasterKeyBlob* sealed) {
    uint8_t key[kKeyLen];
    if (!LoadOrCreateWrapKey(key)) return KM_ERROR_UNKNOWN_ERROR;

    uint8_t nonce[kNonceLen];
    if (RAND_bytes(nonce, kNonceLen) != 1) return KM_ERROR_UNKNOWN_ERROR;

    const size_t max_out = sizeof(kMagic) + kNonceLen + plaintext.key_material_size + kTagLen;
    if (!sealed->Reset(max_out)) return KM_ERROR_MEMORY_ALLOCATION_FAILED;

    memcpy(sealed->writable_data(), kMagic, sizeof(kMagic));
    memcpy(sealed->writable_data() + sizeof(kMagic), nonce, kNonceLen);

    EVP_AEAD_CTX* ctx = EVP_AEAD_CTX_new(EVP_aead_aes_256_gcm(), key, kKeyLen, kTagLen);
    if (!ctx) return KM_ERROR_UNKNOWN_ERROR;

    size_t ct_len = 0;
    int ok = EVP_AEAD_CTX_seal(
        ctx,
        sealed->writable_data() + sizeof(kMagic) + kNonceLen,
        &ct_len,
        plaintext.key_material_size + kTagLen,
        nonce, kNonceLen,
        plaintext.key_material, plaintext.key_material_size,
        kMagic, sizeof(kMagic));
    EVP_AEAD_CTX_free(ctx);

    if (!ok) return KM_ERROR_UNKNOWN_ERROR;
    sealed->key_material_size = sizeof(kMagic) + kNonceLen + ct_len;
    return KM_ERROR_OK;
}

keymaster_error_t HybrisDroidUnsealKeyBlob(const KeymasterKeyBlob& sealed,
                                           KeymasterKeyBlob* plaintext,
                                           bool* was_wrapped) {
    if (sealed.key_material_size < sizeof(kMagic) + kNonceLen + kTagLen ||
        memcmp(sealed.key_material, kMagic, sizeof(kMagic)) != 0) {
        *was_wrapped = false;
        return KM_ERROR_OK;
    }
    *was_wrapped = true;

    uint8_t key[kKeyLen];
    if (!LoadOrCreateWrapKey(key)) return KM_ERROR_INVALID_KEY_BLOB;

    const uint8_t* nonce = sealed.key_material + sizeof(kMagic);
    const uint8_t* ct = nonce + kNonceLen;
    const size_t ct_len = sealed.key_material_size - sizeof(kMagic) - kNonceLen;

    if (!plaintext->Reset(ct_len)) return KM_ERROR_MEMORY_ALLOCATION_FAILED;

    EVP_AEAD_CTX* ctx = EVP_AEAD_CTX_new(EVP_aead_aes_256_gcm(), key, kKeyLen, kTagLen);
    if (!ctx) return KM_ERROR_INVALID_KEY_BLOB;

    size_t pt_len = 0;
    int ok = EVP_AEAD_CTX_open(
        ctx,
        plaintext->writable_data(), &pt_len, ct_len,
        nonce, kNonceLen,
        ct, ct_len,
        kMagic, sizeof(kMagic));
    EVP_AEAD_CTX_free(ctx);

    if (!ok) return KM_ERROR_INVALID_KEY_BLOB;
    plaintext->key_material_size = pt_len;
    return KM_ERROR_OK;
}

}  // namespace keymaster
