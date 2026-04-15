/**
 * @file skin_engine.c
 * @brief Main skin_engine coordination layer.
 *
 * Compiled only under ESP-IDF (uses esp_err_t, LVGL, SD, PSRAM).
 * Host unit-test builds do NOT compile this file.
 */

#include "skin_engine.h"
#include "skin_parser.h"
#include "skin_assets.h"
#include "skin_binding.h"
#include "skin_builder.h"
#include "lvgl_port.h"
#include "ui.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* skin_builder.h is an internal header that declares skin_builder_build_screen
 * and deferred_binding_t.  It is not exposed to consumers of skin_engine.h. */

static const char *TAG = "skin_engine";

/* ── Internal: update callback for lv_label (same pattern as main.c) ─── */

static void update_lv_label(render_target_t target, const char *new_text) {
    if (target) {
        lv_label_set_text((lv_obj_t *)target, new_text);
    }
}

/* ── Public API ─────────────────────────────────────────────────────────── */

esp_err_t skin_engine_init(skin_engine_t *engine,
                           render_engine_t *render,
                           const char *skin_dir) {
    if (!engine || !render || !skin_dir) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(engine, 0, sizeof(*engine));
    engine->render = render;
    strncpy(engine->skin_dir, skin_dir, sizeof(engine->skin_dir) - 1);
    return ESP_OK;
}

esp_err_t skin_engine_load(skin_engine_t *engine) {
    if (!engine) return ESP_ERR_INVALID_ARG;

    /* ── 1. Build path to skin.json ──────────────────────────────────── */
    char json_path[256];
    snprintf(json_path, sizeof(json_path), "%s/skin.json", engine->skin_dir);

    /* ── 2. Read file into heap buffer ──────────────────────────────── */
    FILE *f = fopen(json_path, "r");
    if (!f) {
        ESP_LOGE(TAG, "Cannot open %s", json_path);
        return ESP_ERR_NOT_FOUND;
    }

    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (fsize <= 0) {
        fclose(f);
        return ESP_ERR_INVALID_SIZE;
    }

    char *json_buf = (char *)malloc((size_t)fsize + 1);
    if (!json_buf) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }

    size_t nread = fread(json_buf, 1, (size_t)fsize, f);
    fclose(f);
    json_buf[nread] = '\0';

    /* ── 3. Parse JSON ───────────────────────────────────────────────── */
    skin_desc_t *desc = (skin_desc_t *)malloc(sizeof(skin_desc_t));
    if (!desc) {
        free(json_buf);
        return ESP_ERR_NO_MEM;
    }

    int parse_rc = skin_json_parse(json_buf, desc);
    free(json_buf);

    if (parse_rc != SKIN_PARSE_OK) {
        ESP_LOGE(TAG, "skin_json_parse failed: %d", parse_rc);
        free(desc);
        return ESP_FAIL;
    }

    /* ── 4. Build LVGL screens ───────────────────────────────────────── */
    /* Binding list (deferred until after widget creation) */
#define MAX_DEFERRED 16
    typedef struct { lv_obj_t *target; skin_binding_info_t info; } local_binding_t;
    local_binding_t deferred[MAX_DEFERRED];
    uint8_t deferred_count = 0;

    uint8_t nscreens = desc->screen_count;
    if (nscreens > SKIN_MAX_SCREENS) nscreens = SKIN_MAX_SCREENS;

    lvgl_port_lock(-1);

    for (uint8_t si = 0; si < nscreens; si++) {
        lv_obj_t *scr = lv_obj_create(NULL);
        engine->screens[si] = scr;
        skin_builder_build_screen(scr, &desc->screens[si],
                                  NULL,
                                  (void *)deferred, &deferred_count, MAX_DEFERRED);
    }
    engine->screen_count = nscreens;

    /* Register bindings */
    render_engine_init(engine->render);
    for (uint8_t bi = 0; bi < deferred_count; bi++) {
        local_binding_t *d = &deferred[bi];
        const void *ctx = (d->info.field_offset == SIZE_MAX)
                          ? NULL
                          : (const void *)d->info.field_offset;
        render_engine_bind(engine->render,
                           d->target,
                           d->info.packet_type,
                           d->info.formatter,
                           ctx,
                           update_lv_label);
    }

    lv_scr_load(engine->screens[0]);
    lvgl_port_unlock();

    free(desc);
    engine->loaded          = true;
    engine->fallback_active = false;
    ESP_LOGI(TAG, "Skin '%s' loaded (%u screens, %u bindings)",
             engine->skin_dir, engine->screen_count, deferred_count);
    return ESP_OK;
}

esp_err_t skin_engine_unload(skin_engine_t *engine) {
    if (!engine) return ESP_ERR_INVALID_ARG;
    if (!engine->loaded && !engine->fallback_active) {
        return ESP_ERR_INVALID_STATE;
    }

    lvgl_port_lock(-1);
    for (uint8_t i = 0; i < engine->screen_count; i++) {
        if (engine->screens[i]) {
            lv_obj_del(engine->screens[i]);
            engine->screens[i] = NULL;
        }
    }
    render_engine_init(engine->render);
    lvgl_port_unlock();

    /* Free PSRAM assets */
    for (uint8_t i = 0; i < engine->asset_count; i++) {
        if (engine->assets[i].psram_buf) {
            heap_caps_free(engine->assets[i].psram_buf);
            engine->assets[i].psram_buf = NULL;
        }
    }
    engine->asset_count     = 0;
    engine->screen_count    = 0;
    engine->loaded          = false;
    engine->fallback_active = false;
    return ESP_OK;
}

esp_err_t skin_engine_switch(skin_engine_t *engine, const char *new_skin_dir) {
    if (!engine || !new_skin_dir) return ESP_ERR_INVALID_ARG;

    skin_engine_unload(engine);

    strncpy(engine->skin_dir, new_skin_dir, sizeof(engine->skin_dir) - 1);
    engine->skin_dir[sizeof(engine->skin_dir) - 1] = '\0';

    esp_err_t rc = skin_engine_load(engine);
    if (rc != ESP_OK) {
        ESP_LOGW(TAG, "Skin switch failed (%s); activating fallback", new_skin_dir);
        skin_engine_fallback(engine);
    }
    return rc;
}

void skin_engine_fallback(skin_engine_t *engine) {
    if (!engine) return;

    lvgl_port_lock(-1);
    ui_init();
    lvgl_port_unlock();

    engine->loaded          = false;
    engine->fallback_active = true;
    ESP_LOGI(TAG, "Fallback skin (ui_Bench1) activated");
}

esp_err_t skin_engine_show_screen(skin_engine_t *engine, uint8_t index) {
    if (!engine || !engine->loaded) return ESP_ERR_INVALID_STATE;
    if (index >= engine->screen_count) return ESP_ERR_INVALID_ARG;

    lvgl_port_lock(-1);
    lv_scr_load(engine->screens[index]);
    lvgl_port_unlock();
    return ESP_OK;
}
