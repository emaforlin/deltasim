#include "license.h"

#include <string.h>

license_result_t license_check(const uint8_t *cert, size_t cert_len, const uint8_t device_mac[LICENSE_MAC_SIZE],
                               const license_trust_t *trust, license_fields_t *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof *out);
    }
    if (device_mac == NULL || trust == NULL || trust->verify == NULL || (trust->keys == NULL && trust->key_count > 0)) {
        return LICENSE_INVALID_ARG;
    }
    if (cert == NULL || cert_len == 0) {
        return LICENSE_MISSING;
    }
    if (cert_len != LICENSE_CERT_SIZE) {
        return LICENSE_BAD_LENGTH;
    }
    if (cert[0] != LICENSE_FORMAT_VERSION) {
        return LICENSE_UNKNOWN_VERSION;
    }

    const license_key_t *key = NULL;
    for (size_t i = 0; i < trust->key_count; i++) {
        if (trust->keys[i].key_id == cert[1]) {
            key = &trust->keys[i];
            break;
        }
    }
    if (key == NULL) {
        return LICENSE_UNKNOWN_KEY;
    }

    switch (trust->verify(key->public_key, cert, LICENSE_SIGNED_SIZE, cert + LICENSE_SIGNED_SIZE)) {
    case LICENSE_VERIFY_OK:
        break;
    case LICENSE_VERIFY_BAD:
        return LICENSE_BAD_SIGNATURE;
    case LICENSE_VERIFY_FAILED:
    default:
        return LICENSE_VERIFY_ERROR;
    }

    if (out != NULL) {
        out->version = cert[0];
        out->key_id = cert[1];
        memcpy(out->mac, cert + 2, LICENSE_MAC_SIZE);
        memcpy(out->license_id, cert + 8, LICENSE_ID_SIZE);
        memcpy(out->user_id, cert + 24, LICENSE_ID_SIZE);
        out->issued_at = (uint32_t)cert[40] | ((uint32_t)cert[41] << 8) | ((uint32_t)cert[42] << 16) |
                         ((uint32_t)cert[43] << 24);
    }

    return memcmp(cert + 2, device_mac, LICENSE_MAC_SIZE) == 0 ? LICENSE_VALID : LICENSE_WRONG_DEVICE;
}

const char *license_result_name(license_result_t result)
{
    switch (result) {
    case LICENSE_VALID:
        return "valid";
    case LICENSE_MISSING:
        return "missing";
    case LICENSE_BAD_LENGTH:
        return "bad_length";
    case LICENSE_UNKNOWN_VERSION:
        return "unknown_version";
    case LICENSE_UNKNOWN_KEY:
        return "unknown_key";
    case LICENSE_BAD_SIGNATURE:
        return "bad_signature";
    case LICENSE_WRONG_DEVICE:
        return "wrong_device";
    case LICENSE_VERIFY_ERROR:
        return "verify_error";
    case LICENSE_INVALID_ARG:
        return "invalid_arg";
    }
    return "unknown";
}
