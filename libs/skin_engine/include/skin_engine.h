/**
 * @file skin_engine.h
 * @brief Public API for the skin_engine component.
 *
 * Compiles on both ESP-IDF and desktop (simulation) builds.
 * Platform-specific helpers (heap_caps, FreeRTOS) are resolved via
 * esp_compat.h on the desktop side.
 */

#ifndef SKIN_ENGINE_H
#define SKIN_ENGINE_H

#include <stdbool.h>
#include <stdint.h>

#include "render_engine.h"
#include "skin_types.h"

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
#include "esp_compat.h"
#endif
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── Capacity constants ────────────────────────────────────────────────── */

#define SKIN_MAX_ASSETS 16
#define SKIN_MAX_SCREENS 4
#define SKIN_DIR_MAX 128 /**< Buffer size for a skin directory path, NUL included */

/* ── Firmware asset runtime ────────────────────────────────────────────────
 *
 * Extends the host-safe skin_asset_t (path + type, defined in skin_types.h)
 * with LVGL-specific runtime data that only exists on the target firmware.
 */
typedef struct {
	skin_asset_t base; /**< Path + type — shared with host */
	void *psram_buf;   /**< PSRAM allocation              */
	size_t size;	   /**< Allocation size in bytes      */
	union {
		const lv_font_t *font;
		lv_image_dsc_t img_dsc;
	};
} skin_asset_runtime_t;

/* ── LVGL lock ─────────────────────────────────────────────────────────────
 *
 * The lock is the caller's: which LVGL port the board runs, and whether it
 * needs a lock at all, is not this library's business. The firmware passes
 * its port's lock/unlock; a caller that runs LVGL on its own thread (the
 * simulation, the tests) passes none. The signatures match the usual LVGL
 * port shape (bool lock(int timeout_ms), void unlock(void)), so a port's own
 * functions go in as they are.
 *
 * Only skin_engine_load() takes it. Every other LVGL entry point documents
 * that its caller holds the lock already.
 */
typedef struct {
	bool (*lock)(int timeout_ms); /**< timeout_ms < 0 waits forever */
	void (*unlock)(void);
} skin_engine_lock_ops_t;

/* ── Engine context ────────────────────────────────────────────────────── */

typedef struct {
	render_engine_t *render;	/**< Borrowed; not owned           */
	skin_engine_lock_ops_t lock; /**< Copied at init; empty = no lock */
	char skin_dir[SKIN_DIR_MAX]; /**< e.g. /sdcard/skins/default    */
	lv_obj_t *screens[SKIN_MAX_SCREENS];
	uint8_t screen_count;
	uint8_t active_screen;
	skin_asset_runtime_t assets[SKIN_MAX_ASSETS];
	uint8_t asset_count;
	skin_desc_t *desc; /**< Parsed descriptor between load phases */
	bool loaded;
	bool fallback_active; /**< Error screen is up instead of a skin */

	/* Built-in screen that needs no SD asset. Shown while a skin is being
	 * swapped — LVGL must never be left with its active screen deleted — and
	 * as the error screen when no skin can be loaded. Created on first use,
	 * lives as long as the engine, and is never part of screens[], so
	 * skin_engine_unload() never deletes it. */
	lv_obj_t *placeholder;
	lv_obj_t *placeholder_label;
} skin_engine_t;

/* ── Runtime switching ─────────────────────────────────────────────────────
 *
 * Two phases, so a caller can act between "the new skin is known good" and
 * "the old one is torn down" (the firmware blanks the backlight there):
 *
 *   skin_engine_stage()   parse <dir>/skin.json. No LVGL, no lock, touches
 *                         nothing in the engine — a typo or broken JSON is
 *                         rejected with the current skin still up.
 *   skin_engine_commit()  tear down, load assets, build. LVGL lock held.
 *
 * skin_engine_switch() / skin_engine_reload() chain the two for callers with
 * nothing to do in between. See docs/architecture/skin-switch.md.
 */

/** A parsed skin that has not been built yet. Owned by the caller until
 *  skin_engine_commit() consumes it or skin_staged_discard() drops it. */
typedef struct {
	char dir[SKIN_DIR_MAX];
	skin_desc_t *desc;
} skin_staged_t;

typedef enum {
	SKIN_SWITCH_OK,			 /**< New skin built, screen 0 shown             */
	SKIN_SWITCH_NOOP,		 /**< Already the active skin; nothing touched  */
	SKIN_SWITCH_REJECTED,	 /**< Staging failed; nothing touched           */
	SKIN_SWITCH_ROLLED_BACK, /**< New skin failed; previous one rebuilt     */
	SKIN_SWITCH_FAILED,		 /**< Nothing could be built; error screen up   */
} skin_switch_result_t;

/* ── Public API ────────────────────────────────────────────────────────── */

/**
 * @brief Initialise the engine context.
 *
 * Does not read any files or create LVGL objects.  Safe to call before
 * LVGL is initialised.
 *
 * @param engine    Pre-allocated context struct.
 * @param render    Pointer to the caller's render_engine_t (not copied).
 * @param skin_dir  Absolute path to the skin directory on the SD card,
 *                  e.g. "/sdcard/skins/default".
 * @param lock      LVGL lock for skin_engine_load(), copied; NULL for none.
 * @return ESP_OK, or ESP_ERR_INVALID_ARG for a NULL engine, render or
 *         skin_dir, or a lock with only one of lock/unlock set.
 */
esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render, const char *skin_dir,
						   const skin_engine_lock_ops_t *lock);

/**
 * @brief Parse skin.json and load assets from SD into PSRAM.
 *
 * No LVGL dependency — safe to call before LVGL is initialised.
 * Stores the parsed descriptor in engine->desc for the build phase.
 *
 * @return ESP_OK on success.
 */
esp_err_t skin_engine_load_assets(skin_engine_t *engine);

/**
 * @brief Load the assets of a skin skin_engine_stage() already parsed.
 *
 * skin_engine_load_assets() split in two, so a caller can tell a bad
 * skin.json (the stage failed) from a bad asset (this failed). No LVGL
 * dependency. Sets engine->skin_dir to staged->dir and, on success, stores
 * the descriptor in engine->desc for skin_engine_build_ui().
 *
 * Takes ownership of staged->desc on every path and leaves it NULL.
 *
 * @return ESP_OK; ESP_ERR_INVALID_ARG for a NULL argument or an empty stage;
 *         else the asset load error, as from skin_engine_load_assets().
 */
esp_err_t skin_engine_load_staged_assets(skin_engine_t *engine, skin_staged_t *staged);

/**
 * @brief Build LVGL widgets from previously loaded assets and load the screen.
 *
 * Must be called after LVGL is initialised and a successful
 * skin_engine_load_assets(). Caller must hold the LVGL lock.
 *
 * @return ESP_OK on success.
 */
esp_err_t skin_engine_build_ui(skin_engine_t *engine);

/**
 * @brief Convenience wrapper: calls load_assets + build_ui in sequence.
 *
 * Takes the lock given to skin_engine_init() around build_ui, so the caller
 * must not hold a non-recursive one.
 *
 * @return ESP_OK on success.
 */
esp_err_t skin_engine_load(skin_engine_t *engine);

/**
 * @brief Tear the skin down: bindings, LVGL objects and PSRAM asset buffers.
 *
 * Tears down innermost-out, so nothing outlives what it points at: the render
 * engine's binding table and the debug overlay's per-index state are reset
 * first, then the screens are deleted (LV_EVENT_DELETE frees each widget's
 * user_data config), and only then are the fonts and image buffers released.
 *
 * Safe to call on a partially-loaded or already-unloaded engine.
 *
 * @note The caller must always hold the LVGL lock: this resets the render
 *       bindings, deletes the screens, and destroys the fonts built from the
 *       assets. The one caller that cannot take the lock — the rollback in
 *       skin_engine_load_assets(), which runs before LVGL is initialised — does
 *       not call this at all; it releases the asset buffers directly, which is
 *       why the contract here needs no exception.
 *
 * @param engine  The engine context to unload.
 */
void skin_engine_unload(skin_engine_t *engine);

/**
 * @brief Parse "<skin_dir>/skin.json" into @p out without touching any engine.
 *
 * No LVGL calls and no lock needed. On failure @p out holds nothing to free.
 *
 * @return ESP_OK; ESP_ERR_INVALID_SIZE if @p skin_dir does not fit
 *         SKIN_DIR_MAX; ESP_ERR_NOT_FOUND if skin.json is missing;
 *         ESP_ERR_NO_MEM; ESP_FAIL for JSON the parser rejects.
 */
esp_err_t skin_engine_stage(const char *skin_dir, skin_staged_t *out);

/** @brief Free a staged skin that will not be committed. Safe on an empty one. */
void skin_staged_discard(skin_staged_t *staged);

/**
 * @brief Replace the active skin with a staged one.
 *
 * Shows the placeholder, unloads the current skin, loads the staged skin's
 * assets and builds it on screen 0. If that fails, the previous skin is
 * rebuilt from its directory; if that fails too, the error screen is shown.
 * The engine is always left in a consistent state — never with a deleted
 * active screen or bindings pointing at freed widgets.
 *
 * Only one skin is ever resident: the old one is released before the new one
 * is loaded, because PSRAM cannot be assumed to hold two.
 *
 * Caller must hold the LVGL lock. Always consumes @p staged.
 *
 * @param force  Rebuild even if @p staged is the active skin (RELOAD). When
 *               false, committing the active skin is a SKIN_SWITCH_NOOP —
 *               unless the error screen is up, which always retries.
 */
skin_switch_result_t skin_engine_commit(skin_engine_t *engine, skin_staged_t *staged, bool force);

/**
 * @brief Stage + commit in one call. Caller must hold the LVGL lock.
 *
 * @param stage_err  Optional; receives the skin_engine_stage() error when the
 *                   result is SKIN_SWITCH_REJECTED, ESP_OK otherwise.
 */
skin_switch_result_t skin_engine_switch(skin_engine_t *engine, const char *skin_dir, esp_err_t *stage_err);

/**
 * @brief Rebuild the current skin from storage (picks up edits). Caller must
 *        hold the LVGL lock.
 *
 * Also retries the last requested skin when the error screen is up. A skin
 * whose JSON no longer parses is SKIN_SWITCH_REJECTED and stays on screen.
 */
skin_switch_result_t skin_engine_reload(skin_engine_t *engine, esp_err_t *stage_err);

/**
 * @brief Show the built-in error screen with @p msg and set fallback_active.
 *
 * Needs no SD asset (built-in font). Use it when there is no skin to show at
 * all — e.g. at boot without an SD card. Does not unload anything; the caller
 * decides whether a skin should still be resident. Caller must hold the LVGL
 * lock.
 */
void skin_engine_show_error(skin_engine_t *engine, const char *msg);

/**
 * @brief Whether @p skin_dir is the skin on screen right now — i.e. what a
 *        non-forced skin_engine_commit() would treat as a SKIN_SWITCH_NOOP.
 *
 * Lets a caller skip its own preparation (the firmware blanks the backlight)
 * for a switch that would do nothing. False while the error screen is up.
 */
bool skin_engine_is_current(const skin_engine_t *engine, const char *skin_dir);

/** @brief Human-readable name of a switch result, for logs. */
const char *skin_switch_result_str(skin_switch_result_t result);

/**
 * @brief Display a specific screen.
 *
 * @param engine  The engine context.
 * @param screen_index  The index of the screen to display.
 */
void skin_engine_show_screen(skin_engine_t *engine, uint8_t screen_index);

/**
 * @brief Retrieve a loaded image descriptor by its relative path ID.
 *
 * @param engine  The engine context.
 * @param path    The relative path to the image asset.
 * @return Pointer to the LVGL image descriptor, or NULL if not found.
 */
const lv_image_dsc_t *skin_engine_get_image(skin_engine_t *engine, const char *path);

/**
 * @brief Retrieve a loaded font by its relative path ID.
 *
 * @param engine  The engine context.
 * @param path    The relative path to the font asset.
 * @return Pointer to the LVGL font, or NULL if not found.
 */
const lv_font_t *skin_engine_get_font(skin_engine_t *engine, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_ENGINE_H */