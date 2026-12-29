/**
 * @file mbedtls_config.h
 * @brief What the exporter builds of Mbed TLS: a PEM public key and RSA-PSS with SHA-256.
 *
 * Passed as MBEDTLS_CONFIG_FILE. No TLS, no X.509, no PSA, no ciphers and no random
 * numbers: verifying a signature needs none.
 */

#ifndef EXPORTER_MBEDTLS_CONFIG_H
#define EXPORTER_MBEDTLS_CONFIG_H

#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_BASE64_C
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_MD_C
#define MBEDTLS_OID_C
#define MBEDTLS_PEM_PARSE_C
#define MBEDTLS_PKCS1_V21
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_PLATFORM_C /* check_config.h requires it on Windows */
#define MBEDTLS_RSA_C
#define MBEDTLS_SHA256_C

#endif /* EXPORTER_MBEDTLS_CONFIG_H */
