#include "firmware_signature.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>

#include "telemetry_protocol.h"
#include "xfer_sha256.h"

namespace {

/* ESP-IDF's ets_secure_boot_signature_t and ets_secure_boot_sig_block_t, RSA-3072. */
constexpr size_t kSectorSize = 4096;
constexpr size_t kMaxBlocks = 3;
constexpr size_t kBlockSize = 1216;
constexpr uint8_t kBlockMagic = 0xE7;
constexpr uint8_t kBlockVersionRsa = 0x02;
constexpr size_t kDigestOffset = 4;
constexpr size_t kSignatureOffset = 812;  // after the digest and the key: n, e, r and m'
constexpr size_t kSignatureSize = 384;
constexpr size_t kCrcOffset = kSignatureOffset + kSignatureSize;  // of the bytes before it, little-endian
constexpr int kSaltSize = 32;

using Digest = std::array<uint8_t, XFER_SHA256_LEN>;

/* An RSA-3072 public key read from PEM. */
class PublicKey {
 public:
    explicit PublicKey(std::string_view pem) {
        mbedtls_pk_init(&m_pk);
        const std::string text(pem);  // the parser wants the terminating NUL, and counts it
        m_ok = mbedtls_pk_parse_public_key(&m_pk, reinterpret_cast<const unsigned char*>(text.c_str()),
                                           text.size() + 1) == 0 &&
               mbedtls_pk_get_type(&m_pk) == MBEDTLS_PK_RSA &&
               mbedtls_rsa_get_len(mbedtls_pk_rsa(m_pk)) == kSignatureSize;
    }
    ~PublicKey() { mbedtls_pk_free(&m_pk); }
    PublicKey(const PublicKey&) = delete;
    PublicKey& operator=(const PublicKey&) = delete;

    bool ok() const { return m_ok; }

    /* RSA-PSS over SHA-256, with a signature in RSA's own big-endian order. */
    bool Verifies(const Digest& digest, const std::array<uint8_t, kSignatureSize>& signature) {
        return mbedtls_rsa_rsassa_pss_verify_ext(mbedtls_pk_rsa(m_pk), MBEDTLS_MD_SHA256,
                                                 static_cast<unsigned int>(digest.size()), digest.data(),
                                                 MBEDTLS_MD_SHA256, kSaltSize, signature.data()) == 0;
    }

 private:
    mbedtls_pk_context m_pk;
    bool m_ok = false;
};

bool IsWellFormed(const uint8_t* block, const Digest& digest) {
    const uint8_t* crc = block + kCrcOffset;
    const uint32_t expected = static_cast<uint32_t>(crc[0]) | static_cast<uint32_t>(crc[1]) << 8 |
                              static_cast<uint32_t>(crc[2]) << 16 | static_cast<uint32_t>(crc[3]) << 24;
    return block[0] == kBlockMagic && block[1] == kBlockVersionRsa && telemetry_crc32(block, kCrcOffset) == expected &&
           std::memcmp(block + kDigestOffset, digest.data(), digest.size()) == 0;
}

}  // namespace

std::string CheckFirmwareSignature(const std::vector<uint8_t>& image, std::string_view public_key_pem) {
    PublicKey key(public_key_pem);
    if (!key.ok()) {
        return "the release key cannot be read";
    }

    const std::string not_signed = "it is not signed with the release key";
    if (image.size() < 2 * kSectorSize || image.size() % kSectorSize != 0) {
        return not_signed;
    }
    const size_t signed_size = image.size() - kSectorSize;

    Digest digest;
    xfer_sha256_t ctx;
    xfer_sha256_init(&ctx);
    xfer_sha256_update(&ctx, image.data(), signed_size);
    xfer_sha256_final(&ctx, digest.data());

    for (size_t i = 0; i < kMaxBlocks; i++) {
        const uint8_t* block = image.data() + signed_size + i * kBlockSize;
        if (!IsWellFormed(block, digest)) {
            continue;
        }
        std::array<uint8_t, kSignatureSize> signature;  // stored little-endian
        std::reverse_copy(block + kSignatureOffset, block + kSignatureOffset + kSignatureSize, signature.begin());
        if (key.Verifies(digest, signature)) {
            return "";
        }
    }
    return not_signed;
}
