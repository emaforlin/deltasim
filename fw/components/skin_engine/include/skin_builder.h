/**
 * @file skin_builder.h
 * @brief Internal interface between skin_engine.c and skin_builder.c.
 *
 * Not part of the public skin_engine API.
 * Compiled under ESP-IDF only.
 */

#ifndef SKIN_BUILDER_H
#define SKIN_BUILDER_H

#include "skin_types.h"
#include "skin_binding.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    lv_obj_t            *target;
    skin_binding_info_t  info;
} deferred_binding_t;

/**
 * @brief Instantiate all LVGL widgets described by @p sc on @p parent.
 *
 * Must be called while holding lvgl_port_lock().
 *
 * @param parent         Screen object (lv_obj_create(NULL)).
 * @param sc             Screen descriptor parsed from skin.json.
 * @param asset_lookup   Reserved for future asset-manager integration.
 * @param bindings       Output array for deferred binding records.
 * @param binding_count  In/out counter for the bindings array.
 * @param max_bindings   Capacity of bindings array.
 */
void skin_builder_build_screen(lv_obj_t *parent,
                               const skin_screen_desc_t *sc,
                               void *asset_lookup,
                               deferred_binding_t *bindings,
                               uint8_t *binding_count,
                               uint8_t max_bindings);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_BUILDER_H */
