/**
 * @file skin_parser.h
 * @brief Parse a skin.json string into a skin_desc_t descriptor tree.
 *
 * Depends only on cJSON and the internal skin_types — no LVGL or ESP-IDF
 * dependencies — usable in host unit-test builds.
 */

#ifndef SKIN_PARSER_H
#define SKIN_PARSER_H

#include "skin_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── Return codes ─────────────────────────────────────────────────────── */

#define SKIN_PARSE_OK 0
#define SKIN_PARSE_ERR_NULL_ARG (-1)
#define SKIN_PARSE_ERR_MALFORMED (-2)
#define SKIN_PARSE_ERR_VERSION (-3)
#define SKIN_PARSE_ERR_NO_SCREEN (-4)
#define SKIN_PARSE_ERR_INVALID_WIDGET (-5)

/**
 * @brief Parse a NUL-terminated skin.json string into @p out.
 *
 * Supported schema_version: 1 only.
 *
 * Widget fields that are absent in the JSON are left at their zero-initialised
 * values; the caller should treat them as optional.
 *
 * Widget and screen counts are clamped to SKIN_MAX_WIDGETS_DESC and
 * SKIN_MAX_SCREENS_DESC respectively; excess entries are silently dropped.
 *
 * @param json_str  NUL-terminated UTF-8 JSON text.
 * @param out       Pre-allocated descriptor. Valid only on success; on an
 *                  error its contents are undefined and the caller discards it.
 * @return SKIN_PARSE_OK (0) on success.
 *         SKIN_PARSE_ERR_NULL_ARG   (-1) if either argument is NULL.
 *         SKIN_PARSE_ERR_MALFORMED  (-2) if cJSON cannot parse the string.
 *         SKIN_PARSE_ERR_VERSION    (-3) if schema_version is missing or != 1.
 *         SKIN_PARSE_ERR_NO_SCREEN  (-4) if the screens array is missing/empty.
 *         SKIN_PARSE_ERR_INVALID_WIDGET (-5) if a widget has a value it cannot
 *             show (logged with its screen and widget index): today a
 *             led_strip with an unknown fill_mode, a bad color in leds,
 *             min_val >= max_val, an explicit led_count <= 0, or a bad
 *             "blink" (see docs/architecture/skin-widgets.md).
 */
int skin_json_parse(const char *json_str, skin_desc_t *out);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_PARSER_H */