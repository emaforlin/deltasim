#pragma once

#include "cert_store.h"

/**
 * Test-only (#161, -DFW_CERT_STORE_TEST=ON): classify what the boot read, then
 * replace the certificate for 10 s so the owner can cut the power. Compiles to
 * nothing in any other build.
 */
void cert_store_test_run(const cert_store_t *store, cert_store_status_t status, const uint8_t cert[CERT_STORE_SIZE]);
