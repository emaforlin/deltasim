#include "skin_engine.h"
#include "render_engine.h"
#include "skin_assets.h"
#include "skin_builder.h"
#include "skin_catalog.h"
#include "skin_parser.h"
#include "skin_types.h"
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#else
#include "esp_compat.h"
#endif

static const char *TAG = "SKIN_ENGINE";

/* A skin's images are RGB565 or RGB565A8 (skin_assets.h): without the software
 * renderer for both, LVGL would drop them unseen. This file always builds
 * against the real LVGL, so the check lives here and not in skin_assets.c,
 * which the host tests build against a stub. */
#if !LV_DRAW_SW_SUPPORT_RGB565 || !LV_DRAW_SW_SUPPORT_RGB565A8
#error "skin images need LV_DRAW_SW_SUPPORT_RGB565 and LV_DRAW_SW_SUPPORT_RGB565A8 (libs/lv_conf/lv_conf.h)"
#endif

/* The skin format's header values are LVGL's own. C99 has no _Static_assert:
 * a negative array size stops the build instead. */
typedef char skin_cf_rgb565_matches_lvgl[(SKIN_IMAGE_CF_RGB565 == LV_COLOR_FORMAT_RGB565) ? 1 : -1];
typedef char skin_cf_rgb565a8_matches_lvgl[(SKIN_IMAGE_CF_RGB565A8 == LV_COLOR_FORMAT_RGB565A8) ? 1 : -1];
typedef char skin_flag_compressed_matches_lvgl[(SKIN_IMAGE_FLAG_COMPRESSED == LV_IMAGE_FLAGS_COMPRESSED) ? 1 : -1];
typedef char skin_image_header_matches_lvgl[(SKIN_IMAGE_HEADER_SIZE == sizeof(lv_image_header_t)) ? 1 : -1];

esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render, const char *skin_dir,
						   const skin_engine_lock_ops_t *lock) {
	if (!engine || !render || !skin_dir) {
		return ESP_ERR_INVALID_ARG;
	}
	/* Half a lock would lock and never unlock, or the reverse. */
	if (lock && (!lock->lock != !lock->unlock)) {
		return ESP_ERR_INVALID_ARG;
	}
	memset(engine, 0, sizeof(*engine));
	engine->render = render;
	if (lock) {
		engine->lock = *lock;
	}
	strncpy(engine->skin_dir, skin_dir, sizeof(engine->skin_dir) - 1);
	return ESP_OK;
}

/* Release just the PSRAM asset buffers and any fonts built from them.
 *
 * Split out of skin_engine_unload() because the asset-load rollback path needs
 * exactly this and nothing more: it runs before any UI exists -- and, in
 * firmware, before LVGL is initialised -- so the binding reset and the widget
 * deletion that bracket this step there would be both pointless and impossible
 * to take the LVGL lock for. No font has been built at that point either
 * (skin_engine_build_ui() creates them), so the lv_binfont_destroy() inside
 * skin_asset_free() is unreachable on that path. */
static void release_assets(skin_engine_t *engine) {
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		skin_asset_free(&engine->assets[i]);
	}
	engine->asset_count = 0;
}

void skin_engine_unload(skin_engine_t *engine) {
	if (!engine) {
		return;
	}
	/* Teardown runs innermost-out: every consumer of a resource is detached
	 * before the resource itself is released.
	 *
	 * 1. bindings and the debug overlay point at widgets,
	 * 2. widgets point at fonts and image buffers,
	 * 3. the asset buffers are the resources.
	 *
	 * Releasing (3) first — as this function used to — destroys a font while
	 * labels still carry it in their style and frees buffers that live
	 * img_dsc.data pointers still reference, so any refresh landing in between
	 * draws from freed memory. On ESP32 that is a real window: the LVGL timer
	 * task runs on the other core. */

	/* 1. Detach the consumers. Pure memset, no LVGL calls — which is what
	 * keeps the pre-LVGL-init rollback path (skin_engine_load_assets)
	 * safe. Also clears the debug screen registry and the overlay's
	 * per-binding-index state. */
	render_engine_reset_bindings(engine->render);

	/* 2. Delete the widgets. LV_EVENT_DELETE fires per object, so the configs
	 * attached with skin_bind_user_data() are freed here rather than leaked.
	 * Guarded on page_count so the rollback path makes zero LVGL calls: the
	 * caller only has to hold the LVGL lock when pages actually exist. */
	for (uint8_t i = 0; i < engine->page_count; i++) {
		if (engine->pages[i]) {
			lv_obj_delete(engine->pages[i]);
			engine->pages[i] = NULL;
		}
	}

	/* 3. Release the assets, now that no widget references them. */
	release_assets(engine);

	engine->active_page = 0;
	engine->page_count = 0;
	engine->loaded = false;
	if (engine->desc) {
		free(engine->desc);
		engine->desc = NULL;
	}

	/* fallback_active is cleared here so that a subsequent load starts from a
	 * clean state; skin_engine_show_error() sets it when the built-in error
	 * screen replaces the skin. The placeholder itself is not deleted — it is
	 * not in pages[] and outlives every skin. */
	engine->fallback_active = false;
	ESP_LOGI(TAG, "Engine unloaded; all assets freed");
}

/**
 * @brief Register a unique asset path in the engine's registry.
 *
 * A path already in the registry is deduplicated: ESP_OK, nothing loaded.
 * Returns the skin_asset_load() error on failure, or ESP_ERR_NO_MEM when the
 * registry is full, so the caller can say *why* a skin could not be loaded.
 */
static esp_err_t engine_ensure_asset(skin_engine_t *engine, const char *path, skin_asset_type_t type) {
	if (!path || path[0] == '\0') {
		return ESP_ERR_INVALID_ARG;
	}
	ESP_LOGI(TAG, "Ensuring asset '%s'", path);

	/* Scanned in place rather than copied into a skin_asset_t[] for
	 * skin_asset_find(): that copy was ~1 KB of stack, on a call chain that
	 * already goes through FatFS and, on a runtime skin switch, starts deep
	 * inside the render loop's command dispatch. */
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		if (strncmp(engine->assets[i].base.path, path, SKIN_ASSET_PATH_LEN) == 0) {
			return ESP_OK; /* already loaded – deduplicated */
		}
	}

	if (engine->asset_count >= SKIN_MAX_ASSETS) {
		ESP_LOGW(TAG, "Asset registry full; dropping '%s'", path);
		return ESP_ERR_NO_MEM;
	}

	esp_err_t err = skin_asset_load(engine->skin_dir, path, type, &engine->assets[engine->asset_count]);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "Failed to load asset '%s': 0x%x", path, err);
		return err;
	}
	ESP_LOGD(TAG, "Asset loaded: %s", path);

	engine->asset_count++;
	return ESP_OK;
}

/* Read and parse "<dir>/skin.json" into a new heap descriptor.
 *
 * Touches no engine and no LVGL, which is what lets skin_engine_stage() vet a
 * skin before the one on screen is torn down. The descriptor is ~63 KB, so on
 * the firmware it lands in PSRAM (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384). */
static esp_err_t parse_skin_json(const char *dir, skin_desc_t **out) {
	*out = NULL;

	char json_path[256];
	int n = snprintf(json_path, sizeof(json_path), "%s/skin.json", dir);
	if (n < 0 || (size_t)n >= sizeof(json_path)) {
		return ESP_ERR_INVALID_SIZE;
	}

	struct stat st;
	if (stat(json_path, &st) != 0) {
		ESP_LOGE(TAG, "Skin file not found: %s", json_path);
		return ESP_ERR_NOT_FOUND;
	}
	ESP_LOGI(TAG, "Skin file OK (size: %ld): %s", (long)st.st_size, json_path);

	/* Read file into heap buffer */
	FILE *f = fopen(json_path, "r");
	if (!f) {
		ESP_LOGE(TAG, "Cannot open %s (errno: %d)", json_path, errno);
		return ESP_ERR_NOT_FOUND;
	}

	fseek(f, 0, SEEK_END);
	long fsize = ftell(f);
	fseek(f, 0, SEEK_SET);

	if (fsize <= 0) {
		fclose(f);
		return ESP_ERR_INVALID_SIZE;
	}

	char *json_buf = (char *)malloc((size_t)(fsize + 1));
	if (!json_buf) {
		fclose(f);
		return ESP_ERR_NO_MEM;
	}

	size_t nread = fread(json_buf, 1, (size_t)fsize, f);
	fclose(f);
	json_buf[nread] = '\0';

	skin_desc_t *desc = (skin_desc_t *)malloc(sizeof(skin_desc_t));
	if (!desc) {
		free(json_buf);
		return ESP_ERR_NO_MEM;
	}

	int parse_ret = skin_json_parse(json_buf, desc);
	free(json_buf);

	if (parse_ret != SKIN_PARSE_OK) {
		ESP_LOGE(TAG, "skin.json parse error: %d", parse_ret);
		free(desc);
		return ESP_FAIL;
	}

	ESP_LOGI(TAG, "Parsed skin '%s': %u page(s)", desc->name, desc->page_count);
	*out = desc;
	return ESP_OK;
}

/* Load every unique font and image @p desc references from engine->skin_dir.
 *
 * Takes ownership of @p desc: on success it becomes engine->desc for
 * skin_engine_build_ui(); on failure it is freed together with whatever
 * assets had been loaded so far. */
static esp_err_t load_assets_from_desc(skin_engine_t *engine, skin_desc_t *desc) {
	esp_err_t asset_err = ESP_OK;
	for (uint8_t si = 0; si < desc->page_count && asset_err == ESP_OK; si++) {
		const skin_page_desc_t *sc = &desc->pages[si];
		for (uint8_t wi = 0; wi < sc->widget_count && asset_err == ESP_OK; wi++) {
			const skin_widget_desc_t *w = &sc->widgets[wi];
			if (w->type == SKIN_WIDGET_TYPE_LABEL && w->label.font_id[0] != '\0') {
				asset_err = engine_ensure_asset(engine, w->label.font_id, SKIN_ASSET_FONT);
			} else if (w->type == SKIN_WIDGET_TYPE_IMAGE && w->image.src[0] != '\0') {
				asset_err = engine_ensure_asset(engine, w->image.src, SKIN_ASSET_IMAGE);
			}
		}
	}

	if (asset_err != ESP_OK) {
		ESP_LOGE(TAG, "Asset load failed; rolling back");
		free(desc);
		/* Only the asset buffers exist yet, and LVGL is not initialised on the
		 * firmware boot path -- so release those directly rather than going
		 * through skin_engine_unload(), which touches LVGL and needs its lock. */
		release_assets(engine);
		return asset_err;
	}

	engine->desc = desc;
	ESP_LOGI(TAG, "Assets loaded: %u asset(s) in PSRAM", engine->asset_count);
	return ESP_OK;
}

esp_err_t skin_engine_load_assets(skin_engine_t *engine) {
	if (!engine) {
		return ESP_ERR_INVALID_ARG;
	}
	ESP_LOGI(TAG, "Loading skin from %s", engine->skin_dir);

	skin_desc_t *desc = NULL;
	esp_err_t err = parse_skin_json(engine->skin_dir, &desc);
	if (err != ESP_OK) {
		return err;
	}
	return load_assets_from_desc(engine, desc);
}

esp_err_t skin_engine_load_staged_assets(skin_engine_t *engine, skin_staged_t *staged) {
	if (!staged) {
		return ESP_ERR_INVALID_ARG;
	}
	skin_desc_t *desc = staged->desc;
	staged->desc = NULL; /* ownership moves here, whatever happens next */
	if (!engine || !desc) {
		free(desc);
		return ESP_ERR_INVALID_ARG;
	}
	/* Same size: skin_staged_t.dir is SKIN_DIR_MAX too. */
	strcpy(engine->skin_dir, staged->dir);
	ESP_LOGI(TAG, "Loading skin assets from %s", engine->skin_dir);
	return load_assets_from_desc(engine, desc);
}

esp_err_t skin_engine_build_ui(skin_engine_t *engine) {
	if (!engine || !engine->desc) {
		return ESP_ERR_INVALID_STATE;
	}

	for (uint8_t i = 0; i < engine->asset_count; i++) {
		if (engine->assets[i].base.type == SKIN_ASSET_FONT && engine->assets[i].font == NULL &&
			engine->assets[i].psram_buf != NULL) {
			engine->assets[i].font = lv_binfont_create_from_buffer(engine->assets[i].psram_buf, engine->assets[i].size);
			if (!engine->assets[i].font) {
				ESP_LOGE(TAG, "Font init failed for '%s'", engine->assets[i].base.path);
			} else {
				heap_caps_free(engine->assets[i].psram_buf);
				engine->assets[i].psram_buf = NULL;
				engine->assets[i].size = 0;
			}
#ifdef ESP_PLATFORM
			vTaskDelay(pdMS_TO_TICKS(1));
#endif
		}
	}

	if (!skin_builder_build_ui(engine, engine->desc)) {
		ESP_LOGE(TAG, "Failed to build UI widgets");
		free(engine->desc);
		engine->desc = NULL;
		skin_engine_unload(engine);
		return ESP_FAIL;
	}
	skin_engine_show_page(engine, engine->active_page);

	free(engine->desc);
	engine->desc = NULL;

	engine->loaded = true;
	ESP_LOGI(TAG, "Skin UI built and loaded");
	return ESP_OK;
}

/* The caller's LVGL lock, if it gave one to skin_engine_init(). */
static void engine_lock(skin_engine_t *engine) {
	if (engine->lock.lock) {
		engine->lock.lock(-1);
	}
}

static void engine_unlock(skin_engine_t *engine) {
	if (engine->lock.unlock) {
		engine->lock.unlock();
	}
}

esp_err_t skin_engine_load(skin_engine_t *engine) {
	esp_err_t err = skin_engine_load_assets(engine);
	if (err != ESP_OK) {
		return err;
	}
	engine_lock(engine);
	err = skin_engine_build_ui(engine);
	engine_unlock(engine);
	return err;
}

/* ── Runtime switching ─────────────────────────────────────────────────── */

/* Create the placeholder screen on first use and make it the active screen,
 * with the error label hidden. LVGL lock held. */
static void show_placeholder(skin_engine_t *engine) {
	if (!engine->placeholder) {
		lv_obj_t *scr = lv_obj_create(NULL);
		lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
		lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);

		/* LV_FONT_DEFAULT (the inherited font) is compiled in, so the error
		 * screen works with no SD card at all. */
		lv_obj_t *label = lv_label_create(scr);
		lv_obj_set_width(label, lv_pct(80));
		lv_obj_set_style_text_color(label, lv_color_white(), 0);
		lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
		lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
		lv_obj_center(label);

		engine->placeholder = scr;
		engine->placeholder_label = label;
	}

	lv_obj_add_flag(engine->placeholder_label, LV_OBJ_FLAG_HIDDEN);
	lv_screen_load(engine->placeholder);
}

void skin_engine_show_error(skin_engine_t *engine, const char *msg) {
	if (!engine) {
		return;
	}
	show_placeholder(engine);
	lv_label_set_text(engine->placeholder_label, msg ? msg : "No skin loaded");
	lv_obj_remove_flag(engine->placeholder_label, LV_OBJ_FLAG_HIDDEN);
	engine->fallback_active = true;
	ESP_LOGW(TAG, "Error screen: %s", msg ? msg : "No skin loaded");
}

esp_err_t skin_engine_stage(const char *skin_dir, skin_staged_t *out) {
	if (!out) {
		return ESP_ERR_INVALID_ARG;
	}
	memset(out, 0, sizeof(*out));
	if (!skin_dir || skin_dir[0] == '\0') {
		return ESP_ERR_INVALID_ARG;
	}
	if (strlen(skin_dir) >= sizeof(out->dir)) {
		ESP_LOGE(TAG, "Skin path too long: %s", skin_dir);
		return ESP_ERR_INVALID_SIZE;
	}

	skin_desc_t *desc = NULL;
	esp_err_t err = parse_skin_json(skin_dir, &desc);
	if (err != ESP_OK) {
		return err;
	}
	strcpy(out->dir, skin_dir);
	out->desc = desc;
	return ESP_OK;
}

void skin_staged_discard(skin_staged_t *staged) {
	if (!staged) {
		return;
	}
	free(staged->desc);
	staged->desc = NULL;
}

/* Load assets + build from the directory already in engine->skin_dir. On
 * failure the engine is left unloaded (skin_engine_unload() is idempotent). */
static esp_err_t build_from_desc(skin_engine_t *engine, skin_desc_t *desc) {
	esp_err_t err = load_assets_from_desc(engine, desc);
	if (err == ESP_OK) {
		err = skin_engine_build_ui(engine);
	}
	if (err != ESP_OK) {
		skin_engine_unload(engine);
	}
	return err;
}

skin_switch_result_t skin_engine_commit(skin_engine_t *engine, skin_staged_t *staged, bool force) {
	if (!engine || !staged || !staged->desc) {
		skin_staged_discard(staged);
		return SKIN_SWITCH_REJECTED;
	}

	if (!force && skin_engine_is_current(engine, staged->dir)) {
		ESP_LOGI(TAG, "Skin %s already active; nothing to do", staged->dir);
		skin_staged_discard(staged);
		return SKIN_SWITCH_NOOP;
	}

	/* Rolling back only makes sense to a skin that was actually on screen,
	 * and not to the very skin that is failing now (a RELOAD). */
	char prev_dir[SKIN_DIR_MAX];
	strcpy(prev_dir, engine->skin_dir);
	bool can_roll_back = engine->loaded && !engine->fallback_active && strcmp(prev_dir, staged->dir) != 0;

	ESP_LOGI(TAG, "Switching skin: %s -> %s", engine->loaded ? prev_dir : "(none)", staged->dir);

	/* The active screen is about to be deleted: park LVGL on the placeholder
	 * first, or it is left pointing at nothing (lv_obj_delete sets
	 * act_scr = NULL). Then release the old skin before loading the new one —
	 * only one skin is ever resident. */
	show_placeholder(engine);
	skin_engine_unload(engine);

	strcpy(engine->skin_dir, staged->dir);
	skin_desc_t *desc = staged->desc;
	staged->desc = NULL; /* ownership moves to build_from_desc */

	esp_err_t err = build_from_desc(engine, desc);
	if (err == ESP_OK) {
		ESP_LOGI(TAG, "Skin switched to %s", engine->skin_dir);
		return SKIN_SWITCH_OK;
	}
	ESP_LOGE(TAG, "Skin %s failed to load (0x%x)", engine->skin_dir, err);

	char failed_dir[SKIN_DIR_MAX];
	strcpy(failed_dir, engine->skin_dir);

	if (can_roll_back) {
		ESP_LOGW(TAG, "Rolling back to %s", prev_dir);
		strcpy(engine->skin_dir, prev_dir);
		skin_desc_t *prev_desc = NULL;
		esp_err_t rb_err = parse_skin_json(prev_dir, &prev_desc);
		if (rb_err == ESP_OK) {
			rb_err = build_from_desc(engine, prev_desc);
		}
		if (rb_err == ESP_OK) {
			return SKIN_SWITCH_ROLLED_BACK;
		}
		ESP_LOGE(TAG, "Rollback to %s failed too (0x%x)", prev_dir, rb_err);
	}

	/* Keep the failed skin as the current one, so a RELOAD — or the same
	 * SET_SKIN, which fallback_active stops from being a no-op — retries it. */
	strcpy(engine->skin_dir, failed_dir);

	/* Named as boot names it (dash_app), so a boot failure and the RELOAD
	 * that fails again show the same skin. */
	char name[SKIN_CATALOG_NAME_MAX + 1];
	skin_catalog_basename(failed_dir, name);
	char msg[SKIN_DIR_MAX + 64];
	snprintf(msg, sizeof(msg), "Skin '%s' failed to load\n(%s)", name, skin_engine_load_error_str(err));
	skin_engine_show_error(engine, msg);
	return SKIN_SWITCH_FAILED;
}

skin_switch_result_t skin_engine_switch(skin_engine_t *engine, const char *skin_dir, esp_err_t *stage_err) {
	skin_staged_t staged;
	esp_err_t err = engine ? skin_engine_stage(skin_dir, &staged) : ESP_ERR_INVALID_ARG;
	if (stage_err) {
		*stage_err = err;
	}
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "Skin %s rejected (0x%x); current skin kept", skin_dir ? skin_dir : "(null)", err);
		return SKIN_SWITCH_REJECTED;
	}
	return skin_engine_commit(engine, &staged, false);
}

skin_switch_result_t skin_engine_reload(skin_engine_t *engine, esp_err_t *stage_err) {
	if (!engine || engine->skin_dir[0] == '\0') {
		if (stage_err) {
			*stage_err = ESP_ERR_INVALID_STATE;
		}
		return SKIN_SWITCH_REJECTED;
	}

	skin_staged_t staged;
	esp_err_t err = skin_engine_stage(engine->skin_dir, &staged);
	if (stage_err) {
		*stage_err = err;
	}
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "Reload of %s rejected (0x%x); current skin kept", engine->skin_dir, err);
		return SKIN_SWITCH_REJECTED;
	}
	return skin_engine_commit(engine, &staged, true);
}

bool skin_engine_is_current(const skin_engine_t *engine, const char *skin_dir) {
	return engine && skin_dir && engine->loaded && !engine->fallback_active && strcmp(skin_dir, engine->skin_dir) == 0;
}

const char *skin_switch_result_str(skin_switch_result_t result) {
	switch (result) {
	case SKIN_SWITCH_OK:
		return "ok";
	case SKIN_SWITCH_NOOP:
		return "no-op";
	case SKIN_SWITCH_REJECTED:
		return "rejected";
	case SKIN_SWITCH_ROLLED_BACK:
		return "rolled back";
	case SKIN_SWITCH_FAILED:
		return "failed";
	}
	return "?";
}

void skin_engine_show_page(skin_engine_t *engine, uint8_t page_index) {
	if (!engine || page_index >= engine->page_count) {
		return;
	}
	lv_screen_load(engine->pages[page_index]);
	engine->active_page = page_index;
}

const lv_image_dsc_t *skin_engine_get_image(skin_engine_t *engine, const char *path) {
	if (!engine || !path) {
		return NULL;
	}
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		if (engine->assets[i].base.type == SKIN_ASSET_IMAGE &&
			strncmp(engine->assets[i].base.path, path, SKIN_ASSET_PATH_LEN) == 0) {

			/* Lazy instantiate image descriptor if needed */
			if (engine->assets[i].img_dsc.data == NULL && engine->assets[i].psram_buf != NULL) {
				memcpy(&engine->assets[i].img_dsc.header, engine->assets[i].psram_buf, SKIN_IMAGE_HEADER_SIZE);
				engine->assets[i].img_dsc.data = (const uint8_t *)engine->assets[i].psram_buf + SKIN_IMAGE_HEADER_SIZE;
				engine->assets[i].img_dsc.data_size = engine->assets[i].size - SKIN_IMAGE_HEADER_SIZE;
			}
			return &engine->assets[i].img_dsc;
		}
	}
	return NULL;
}

const lv_font_t *skin_engine_get_font(skin_engine_t *engine, const char *path) {
	if (!engine || !path) {
		return NULL;
	}
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		if (engine->assets[i].base.type == SKIN_ASSET_FONT &&
			strncmp(engine->assets[i].base.path, path, SKIN_ASSET_PATH_LEN) == 0) {
			return engine->assets[i].font;
		}
	}
	return NULL;
}
