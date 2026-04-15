#include "skin_color.h"
#include <stdlib.h>
#include <string.h>

bool skin_color_parse(const char *hex, skin_color_t *out) {
    if (!hex || !out) {
        return false;
    }

    if (hex[0] != '#') {
        return false;
    }

    const char *digits = hex + 1;
    size_t len = strlen(digits);
    if (len != 8) {
        return false;
    }

    /* Reject non-hex characters before calling strtoul */
    for (size_t i = 0; i < 8; i++) {
        char c = digits[i];
        if (!((c >= '0' && c <= '9') ||
              (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) {
            return false;
        }
    }

    char *endptr = NULL;
    unsigned long val = strtoul(digits, &endptr, 16);
    if (endptr == NULL || *endptr != '\0') {
        return false;
    }

    out->a = (uint8_t)((val >> 24) & 0xFFU);
    out->r = (uint8_t)((val >> 16) & 0xFFU);
    out->g = (uint8_t)((val >>  8) & 0xFFU);
    out->b = (uint8_t)((val >>  0) & 0xFFU);
    return true;
}
