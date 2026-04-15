/**
 * @file skin_binding.h
 * @brief Binding key → render_engine parameter resolution.
 *
 * Maps "powertrain.rpm" / "session.current_lap" / … strings (as they appear
 * in skin.json) to the three arguments needed by render_engine_bind():
 *   - telemetry_packet_type_t
 *   - field_offset (offsetof result; SIZE_MAX ↔ ctx = NULL)
 *   - render_fmt_fn_t formatter
 *
 * Pure C, no LVGL dependency — usable in host unit-test builds.
 */

#ifndef SKIN_BINDING_H
#define SKIN_BINDING_H

#include "render_engine.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Resolved parameters for a single binding key.
 *
 * Pass these directly to render_engine_bind():
 *   render_engine_bind(engine, target, info.packet_type, info.formatter,
 *       (info.field_offset == SIZE_MAX) ? NULL : (const void *)info.field_offset,
 *       update_cb);
 */
typedef struct {
    telemetry_packet_type_t packet_type;  /**< Which telemetry packet carries this field */
    size_t                  field_offset; /**< offsetof result; SIZE_MAX → ctx = NULL   */
    render_fmt_fn_t         formatter;   /**< Formatter function pointer               */
} skin_binding_info_t;

/**
 * @brief Resolve a binding key to its render-engine parameters.
 *
 * Performs a linear search through the static binding table.
 *
 * @param key  NUL-terminated binding key, e.g. "powertrain.rpm".
 * @param out  Destination; written only on success.
 * @return true  when @p key is known.
 * @return false when @p key is unknown or either argument is NULL; the caller
 *              should log a warning and skip or use static_text.
 */
bool skin_binding_resolve(const char *key, skin_binding_info_t *out);

/** @brief Return the total number of entries in the static binding table. */
size_t skin_binding_table_size(void);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_BINDING_H */
