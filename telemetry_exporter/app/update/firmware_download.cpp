#include "firmware_download.h"

#include <algorithm>
#include <cctype>

#include "firmware_signature.h"
#include "io/xfer/firmware_image.h"
#include "xfer_sha256.h"

std::string Sha256Hex(const uint8_t* data, size_t len) {
    xfer_sha256_t ctx;
    xfer_sha256_init(&ctx);
    xfer_sha256_update(&ctx, data, len);
    uint8_t digest[XFER_SHA256_LEN];
    xfer_sha256_final(&ctx, digest);

    constexpr char kDigits[] = "0123456789abcdef";
    std::string hex;
    for (const uint8_t byte : digest) {
        hex += kDigits[byte >> 4];
        hex += kDigits[byte & 0x0F];
    }
    return hex;
}

std::string CheckDownloadedFirmware(const std::vector<uint8_t>& bytes, const FirmwareManifest& m,
                                    std::string_view public_key_pem) {
    if (bytes.size() != m.size) {
        return "the download is " + std::to_string(bytes.size()) + " bytes, the manifest says " +
               std::to_string(m.size);
    }
    const std::string sha256 = Sha256Hex(bytes.data(), bytes.size());
    std::string expected = m.sha256;
    std::transform(expected.begin(), expected.end(), expected.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (sha256 != expected) {
        return "its sha256 is " + sha256 + ", the manifest says " + expected;
    }
    const FirmwareImageCheck image = CheckFirmwareImage(bytes);
    if (!image.ok()) {
        return image.message;
    }
    if (image.version != m.version) {
        return "it is firmware " + image.version + ", the manifest says " + m.version;
    }
    return CheckFirmwareSignature(bytes, public_key_pem);
}
