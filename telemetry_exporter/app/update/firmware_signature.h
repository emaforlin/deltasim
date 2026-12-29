/**
 * @file firmware_signature.h
 * @brief Is a firmware image signed with a given key? (#224)
 *
 * The format is what `espsecure.py sign_data --version 2` writes with an RSA-3072 key:
 * the image, padded to a multiple of 4096 bytes, then a 4096-byte signature sector with
 * up to three 1216-byte blocks (ets_secure_boot_sig_block_t in ESP-IDF).
 *
 * Platform-free; tested in tests/exporter/test_firmware_signature.cpp.
 */

#ifndef FIRMWARE_SIGNATURE_H
#define FIRMWARE_SIGNATURE_H

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief One block that verifies is enough, and a malformed block is skipped.
 *
 * The digest is computed from the image and the key is the caller's: the copies inside
 * a block come with the download, so they prove nothing.
 *
 * @return "" when the image is signed with the key in @p public_key_pem, else why not, one line.
 */
std::string CheckFirmwareSignature(const std::vector<uint8_t>& image, std::string_view public_key_pem);

#endif /* FIRMWARE_SIGNATURE_H */
