#ifndef LICENSE_GOLDEN_VECTORS_H
#define LICENSE_GOLDEN_VECTORS_H

/*
 * deltasim-web's device certificate golden vectors (#146), as a C table made at
 * configure time by license_add_golden_vectors() in license_vectors.cmake from
 * tests/license/golden-vectors.json. Used by the host tests and by the board's
 * FW_LICENSE_SELFTEST image.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "license.h"

typedef struct {
    const char *name;     /* the JSON's "name" */
    const char *expected; /* the JSON's "expected": a license_result_name() string */
    uint8_t certificate[LICENSE_CERT_SIZE];
    bool has_fields; /* the JSON has "fields" (the valid ones) */
    license_fields_t fields;
} license_golden_vector_t;

extern const license_key_t license_golden_keys[];
extern const size_t license_golden_key_count;
extern const license_golden_vector_t license_golden_vectors[];
extern const size_t license_golden_vector_count;

#endif /* LICENSE_GOLDEN_VECTORS_H */
