/**
 * @file dash_app.h
 * @brief Boot sequence and system-command dispatch (TELEM_PKT_SYSTEM, 0x10),
 *        shared by the firmware and the simulation.
 *
 * Boot is two phases (dash_app_boot_prepare / dash_app_boot_finish) so the
 * firmware keeps its display bring-up in between. Every opcode is handled here
 * once: argument checks, the screen wrap-around, SET_SKIN name validation and
 * path resolution, and the whole skin switch — stage, is-current, commit,
 * refresh, persist. What only a platform can do (drive a backlight, restart the
 * chip, blank and resync a panel around a switch) comes in through
 * dash_app_hooks_t; a NULL hook means the platform has no such thing.
 */

#ifndef DASH_APP_H
#define DASH_APP_H

#include <stdbool.h>

#include "render_engine.h"
#include "skin_catalog.h"
#include "skin_engine.h"
#include "telemetry_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Platform actions. Every member may be NULL; @c user is passed to each. */
typedef struct {
	/** SET_BACKLIGHT, after the argument is checked and backlight_on updated.
	 *  NULL: the command is logged and otherwise ignored. */
	void (*set_backlight)(void *user, bool on);
	/** REBOOT. Need not return. NULL: logged and ignored. */
	void (*reboot)(void *user);
	/** GET_INFO: send one TELEM_PKT_DEVICE_INFO frame to the host (see
	 *  dash_app_fill_device_info()). NULL: logged and ignored; the
	 *  simulation has no host link. */
	void (*send_device_info)(void *user);
	/** ENTER_UPDATE (#124): hand the link to the bulk transfer at @p baud
	 *  (0 = stay at 115200). Called on the render loop under the LVGL lock, so
	 *  it only records the request; the platform parks rendering after the
	 *  unlock. NULL: logged and ignored; the simulation has nothing to update. */
	void (*enter_update)(void *user, uint32_t baud);
	/** SET_SKIN / RELOAD_SKIN: the staged skin is valid and is not the one on
	 *  screen, and the old skin is about to be torn down. */
	void (*before_commit)(void *user);
	/** After the commit, the binding refresh and any .active write. Called
	 *  exactly once for every before_commit, whatever the result. */
	void (*after_commit)(void *user, skin_switch_result_t result);
	void *user;
} dash_app_hooks_t;

typedef struct {
	skin_engine_t *skin;	/**< Borrowed */
	render_engine_t *render; /**< Borrowed */
	const char *skins_root; /**< SET_SKIN names resolve here; .active lives here. Borrowed. */
	dash_app_hooks_t hooks;
	/** The host's last SET_BACKLIGHT (> 0 %), true until one arrives. Kept
	 *  even without a set_backlight hook, so a platform that has to hold the
	 *  backlight off for a while knows what to restore afterwards. */
	bool backlight_on;
	/** Boot failure text for the error screen, "" when boot went fine. Written
	 *  by dash_app_boot_prepare() / dash_app_boot_finish(). */
	char boot_error[SKIN_DIR_MAX + 64];
	/** The skin boot picked (catalog name, or the last component of
	 *  explicit_dir): what boot_error names. "" until one is chosen. */
	char boot_name[SKIN_CATALOG_NAME_MAX + 1];
	/** SET_SKIN falls back to this skin when the requested one is missing from
	 *  the card. Copied from dash_app_boot_opts_t.default_skin by
	 *  dash_app_boot_prepare(); "" until then, and for none. */
	char default_skin[SKIN_CATALOG_NAME_MAX + 1];
} dash_app_t;

/**
 * @brief Fill in @p app. Reads no files and makes no LVGL calls, so it can
 *        run before dash_app_boot_prepare().
 *
 * @param hooks  Copied; NULL for none at all.
 */
void dash_app_init(dash_app_t *app, skin_engine_t *skin, render_engine_t *render, const char *skins_root,
				   const dash_app_hooks_t *hooks);

typedef struct {
	bool storage_ok;		  /**< false: read nothing, show "No SD card" */
	const char *default_skin; /**< Catalog default, and SET_SKIN's fallback for a missing skin; NULL for none */
	const char *explicit_dir; /**< Boot this directory, skip the catalog (sim --skin); NULL normally */
} dash_app_boot_opts_t;

/**
 * @brief Boot phase 1: choose the skin, stage its skin.json, load its assets.
 *
 * Makes no LVGL call, so it is safe before the display is up (the firmware
 * runs it while the SD card still has the bus to itself). The skin is, in
 * order: opts->explicit_dir; else the catalog's pick (.active, then
 * opts->default_skin, then the first skin found). app->skin->skin_dir is
 * seeded with it even when skin.json or the assets fail to load, so a
 * RELOAD_SKIN from the error screen retries it. With no storage, no skin or a
 * path that does not fit SKIN_DIR_MAX, skin_dir is left empty.
 *
 * The failure text goes to app->boot_error for dash_app_boot_finish(): the
 * reason is skin_engine_stage_error_str() for skin.json,
 * skin_engine_load_error_str() for an asset.
 *
 * @return ESP_OK with the assets loaded; ESP_ERR_INVALID_STATE without
 *         storage; ESP_ERR_NOT_FOUND with no skin; ESP_ERR_INVALID_SIZE for a
 *         path that is too long; else what skin_engine_stage() or
 *         skin_engine_load_staged_assets() returned.
 */
esp_err_t dash_app_boot_prepare(dash_app_t *app, const dash_app_boot_opts_t *opts);

/**
 * @brief Boot phase 2: build the UI, or show why there is none.
 *
 * LVGL must be up and the caller must hold its lock. Builds the skin phase 1
 * loaded, and shows the error screen whenever nothing ended up loaded. A later
 * SET_SKIN / RELOAD_SKIN can still recover from that screen. Logs the outcome.
 */
void dash_app_boot_finish(dash_app_t *app);

/**
 * @brief Execute one system command.
 *
 * Every action is an LVGL call, so the caller must be on the UI thread and
 * hold the LVGL lock if the platform has one. A skin switch runs to
 * completion before this returns, so commands queued behind it apply to the
 * new skin.
 *
 * A frame too short for its opcode is a malformed frame, not a default: the
 * host is out of sync with the opcode table, so it is warned about and
 * dropped. Unknown opcodes are dropped too — a newer exporter may know
 * commands this build does not.
 */
void dash_app_dispatch(dash_app_t *app, const telemetry_command_t *cmd);

/**
 * @brief Fill a DEVICE_INFO payload: the protocol and skin schema versions
 *        this build speaks, plus what only the platform knows.
 *
 * @param fw_version   Copied NUL-padded, truncated to
 *                     TELEM_DEVINFO_FW_VERSION_LEN - 1 characters; NULL is "".
 * @param layout       Partition layout (TELEM_DEVINFO_LAYOUT_*).
 * @param running_slot 0 = ota_0, 1 = ota_1.
 * @param flags        TELEM_DEVINFO_FLAG_* bits.
 */
void dash_app_fill_device_info(telemetry_device_info_t *out, const char *fw_version, uint8_t layout,
							   uint8_t running_slot, uint8_t flags);

#ifdef __cplusplus
}
#endif

#endif /* DASH_APP_H */
