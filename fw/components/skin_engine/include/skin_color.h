/**
 * @file skin_color.h
 * @brief Parse "#AARRGGBB" colour strings into skin_color_t.
 *
 * Pure C, no LVGL or ESP-IDF dependencies — usable in host unit-test builds.
 */

#ifndef SKIN_COLOR_H
#define SKIN_COLOR_H

#include "skin_types.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Parse a colour string in "#AARRGGBB" format.
 *
 * Accepts both upper- and lower-case hex digits.
 * The '#' prefix is mandatory and the total string length must be exactly 9
 * characters (including '#').
 *
 * @param hex  NUL-terminated string, e.g. "#FFAE0000".
 * @param out  Destination; only written on success.
 * @return true  on success.
 * @return false if @p hex is NULL, missing '#', wrong length, or contains
 *               non-hex characters.
 */
bool skin_color_parse(const char *hex, skin_color_t *out);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_COLOR_H */
