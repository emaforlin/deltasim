#include "license_mbedtls.h"

#include "mbedtls/bignum.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"
#include "mbedtls/sha256.h"

license_verify_status_t license_mbedtls_verify(const uint8_t public_key[LICENSE_PUBKEY_SIZE], const uint8_t *message,
                                               size_t message_len, const uint8_t signature[LICENSE_SIGNATURE_SIZE])
{
    mbedtls_ecp_group grp;
    mbedtls_ecp_point q;
    mbedtls_mpi r;
    mbedtls_mpi s;
    unsigned char hash[32];
    license_verify_status_t status = LICENSE_VERIFY_FAILED;

    mbedtls_ecp_group_init(&grp);
    mbedtls_ecp_point_init(&q);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);

    int ret = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
    if (ret == 0) {
        ret = mbedtls_ecp_point_read_binary(&grp, &q, public_key, LICENSE_PUBKEY_SIZE);
    }
    if (ret == 0) {
        ret = mbedtls_ecp_check_pubkey(&grp, &q);
    }
    if (ret == 0) {
        ret = mbedtls_sha256(message, message_len, hash, 0);
    }
    if (ret == 0) {
        ret = mbedtls_mpi_read_binary(&r, signature, 32);
    }
    if (ret == 0) {
        ret = mbedtls_mpi_read_binary(&s, signature + 32, 32);
    }
    if (ret == 0) {
        ret = mbedtls_ecdsa_verify(&grp, hash, sizeof hash, &q, &r, &s);
        if (ret == 0) {
            status = LICENSE_VERIFY_OK;
        } else if (ret == MBEDTLS_ERR_ECP_VERIFY_FAILED) {
            status = LICENSE_VERIFY_BAD;
        }
    }

    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&q);
    mbedtls_ecp_group_free(&grp);
    return status;
}
