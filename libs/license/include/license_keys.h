#ifndef LICENSE_KEYS_H
#define LICENSE_KEYS_H

#include <stddef.h>

#include "license.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The public keys the firmware trusts, found by key_id. Returns the compiled-in
 * table and sets *count, or returns NULL and sets *count to 0 when it is empty.
 * Today: the public test key (key_id 0) when CONFIG_LICENSE_TRUST_TEST_KEY=y.
 */
const license_key_t *license_trusted_keys(size_t *count);

#ifdef __cplusplus
}
#endif

#endif /* LICENSE_KEYS_H */
