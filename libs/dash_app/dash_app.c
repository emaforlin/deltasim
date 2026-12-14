#include "dash_app.h"

#include "render_debug.h"
#include "skin_assets.h"
#include "skin_catalog.h"
#include "skin_parser.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#else
#include "esp_compat.h"
#endif

static const char *TAG = "DASH_APP";

TELEMETRY_STATIC_ASSERT(SKIN_SCHEMA_VERSION >= 0 && SKIN_SCHEMA_VERSION <= UINT8_MAX,
						"DEVICE_INFO carries the skin schema version in one byte");
TELEMETRY_STATIC_ASSERT(LICENSE_MAC_SIZE == TELEM_DEVINFO_MAC_LEN, "DEVICE_INFO carries the whole factory MAC");

void dash_app_init(dash_app_t *app, skin_engine_t *skin, render_engine_t *render, const char *skins_root,
				   const dash_app_hooks_t *hooks) {
	*app = (dash_app_t){
		.skin = skin,
		.render = render,
		.skins_root = skins_root,
		.backlight_on = true,
	};
	if (hooks) {
		app->hooks = *hooks;
	}
}

esp_err_t dash_app_boot_prepare(dash_app_t *app, const dash_app_boot_opts_t *opts) {
	skin_engine_t *skin = app->skin;
	app->boot_error[0] = '\0';
	app->boot_name[0] = '\0';
	/* Kept for SET_SKIN's fallback; copied before the storage check so it holds
	 * even when boot fails and a later SET_SKIN recovers. */
	snprintf(app->default_skin, sizeof(app->default_skin), "%s", opts->default_skin ? opts->default_skin : "");
	/* The skin's path goes straight into skin_dir: a local copy would sit on
	 * the firmware's small main-task stack next to the staged one. It is set
	 * before anything is read, so a RELOAD_SKIN from the error screen retries
	 * this skin whether its skin.json, its assets or its build fail; every
	 * earlier exit leaves it empty (resolve clears it on failure too). */
	skin->skin_dir[0] = '\0';

	app->license_state = opts->license.state;
	app->locked = opts->license.required && opts->license.state != TELEM_LICENSE_VALID;
	if (app->locked) {
		const uint8_t *m = opts->license.mac;
		snprintf(app->boot_error, sizeof(app->boot_error),
				 "This dash is not activated.\n\nActivate it at " DASH_APP_ACTIVATION_PORTAL
				 "\nMAC %02x:%02x:%02x:%02x:%02x:%02x\nReason: %s",
				 m[0], m[1], m[2], m[3], m[4], m[5], dash_app_license_state_name(app->license_state));
		ESP_LOGW(TAG, "locked: licence %s, no skin loaded", dash_app_license_state_name(app->license_state));
		return ESP_ERR_INVALID_STATE;
	}

	if (!opts->storage_ok) {
		snprintf(app->boot_error, sizeof(app->boot_error), "No SD card");
		return ESP_ERR_INVALID_STATE;
	}

	if (opts->explicit_dir) {
		if (strlen(opts->explicit_dir) >= SKIN_DIR_MAX) {
			snprintf(app->boot_error, sizeof(app->boot_error), "Skin path too long:\n%.*s", SKIN_DIR_MAX,
					 opts->explicit_dir);
			return ESP_ERR_INVALID_SIZE;
		}
		snprintf(skin->skin_dir, sizeof(skin->skin_dir), "%s", opts->explicit_dir);
		skin_catalog_basename(skin->skin_dir, app->boot_name);
	} else {
		if (skin_catalog_select_boot(app->skins_root, opts->default_skin, app->boot_name) != ESP_OK) {
			app->boot_name[0] = '\0';
			snprintf(app->boot_error, sizeof(app->boot_error), "No skin found under\n%s", app->skins_root);
			return ESP_ERR_NOT_FOUND;
		}
		if (skin_catalog_resolve(app->skins_root, app->boot_name, skin->skin_dir, sizeof(skin->skin_dir)) != ESP_OK) {
			snprintf(app->boot_error, sizeof(app->boot_error), "Skin path too long:\n%s", app->boot_name);
			return ESP_ERR_INVALID_SIZE;
		}
	}

	/* Staged first, so the error screen can say which file was at fault: a
	 * broken skin.json and a broken asset share their error codes. */
	skin_staged_t staged;
	esp_err_t err = skin_engine_stage(skin->skin_dir, &staged);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "Skin skin.json rejected: %s", esp_err_to_name(err));
		snprintf(app->boot_error, sizeof(app->boot_error), "Skin '%s' failed to load\n(%s)", app->boot_name,
				 skin_engine_stage_error_str(err));
		return err;
	}

	err = skin_engine_load_staged_assets(skin, &staged);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "Skin asset load failed: %s", esp_err_to_name(err));
		snprintf(app->boot_error, sizeof(app->boot_error), "Skin '%s' failed to load\n(%s)", app->boot_name,
				 skin_engine_load_error_str(err));
	}
	return err;
}

void dash_app_boot_finish(dash_app_t *app) {
	skin_engine_t *skin = app->skin;

	if (app->locked) {
		ESP_LOGW(TAG, "boot: lock screen shown (licence %s)", dash_app_license_state_name(app->license_state));
		skin_engine_show_error(skin, app->boot_error);
		return;
	}

	if (skin->desc && skin_engine_build_ui(skin) != ESP_OK) {
		snprintf(app->boot_error, sizeof(app->boot_error), "Skin '%s' failed to build", app->boot_name);
	}
	/* Nothing on screen otherwise: the panel would come up blank with no hint
	 * why. A later SET_SKIN / RELOAD_SKIN can still recover from here. */
	if (!skin->loaded) {
		const char *msg = app->boot_error[0] ? app->boot_error : "No skin loaded";
		ESP_LOGE(TAG, "boot failed: %s", msg);
		skin_engine_show_error(skin, msg);
	} else {
		ESP_LOGI(TAG, "boot: %s loaded", skin->skin_dir);
	}
}

/* SET_SKIN / RELOAD_SKIN, after the target skin has been staged.
 *
 * Staging (parse only, no LVGL) already happened in the caller, so a typo or
 * broken JSON never gets here and never touches the screen. From here on the
 * old skin will be torn down; before_commit is the platform's chance to hide
 * that (the firmware blanks the backlight, because the SD reads into PSRAM
 * contend with the RGB DMA — docs/investigations/lcd-boot-investigation.md).
 *
 * @param persist_name  Name to record in .active on success; NULL for RELOAD. */
static void commit_skin_switch(dash_app_t *app, const char *what, skin_staged_t *staged, bool force,
							   const char *persist_name) {
	/* Checked before before_commit: a switch to the skin already on screen
	 * would otherwise flash the backlight for nothing. */
	if (!force && skin_engine_is_current(app->skin, staged->dir)) {
		ESP_LOGI(TAG, "%s: %s already active — nothing to do", what, staged->dir);
		skin_staged_discard(staged);
		return;
	}

	int64_t start_us = esp_timer_get_time();
	if (app->hooks.before_commit) {
		app->hooks.before_commit(app->hooks.user);
	}
	skin_switch_result_t result = skin_engine_commit(app->skin, staged, force);

	/* The new widgets start at their static text, and the poll only forwards
	 * groups that changed since the last one — without this, rare groups
	 * like session_id would stay blank until their next packet. */
	render_engine_refresh_all(app->render);

	/* Before after_commit, so on the firmware it is written while the
	 * backlight is still off and a glitch from the SD write is hidden too. A
	 * failed write is logged by skin_catalog and does not undo the switch. */
	if (result == SKIN_SWITCH_OK && persist_name) {
		skin_catalog_write_active(app->skins_root, persist_name);
	}

	ESP_LOGI(TAG, "%s: %s in %lld ms (%s, %zu binding(s))", what, skin_switch_result_str(result),
			 (long long)((esp_timer_get_time() - start_us) / 1000), app->skin->skin_dir, app->render->count);

	if (app->hooks.after_commit) {
		app->hooks.after_commit(app->hooks.user, result);
	}
}

/* What a locked dash (#163) still runs: what it takes to activate it, update it or
 * restart it. Everything else is refused, an opcode this build does not know too, so
 * a new opcode stays refused while locked until it is added here on purpose. */
static bool locked_allows(uint8_t command) {
	switch (command) {
	case SYS_CMD_NOP:
	case SYS_CMD_GET_INFO:
	case SYS_CMD_GET_CERT:
	case SYS_CMD_ENTER_UPDATE:
	case SYS_CMD_REBOOT:
		return true;
	default:
		return false;
	}
}

void dash_app_dispatch(dash_app_t *app, const telemetry_command_t *cmd) {
	skin_engine_t *skin = app->skin;
#define REQUIRE_ARGS(n)                                                                                                \
	if (cmd->arg_len < (n)) {                                                                                          \
		ESP_LOGW(TAG, "system cmd 0x%02X (seq %u): expected %d arg(s), got %u", cmd->command, cmd->seq, (int)(n),      \
				 cmd->arg_len);                                                                                        \
		return;                                                                                                        \
	}

	if (app->locked && !locked_allows(cmd->command)) {
		ESP_LOGW(TAG, "system cmd 0x%02X (seq %u) refused: dash locked (licence %s)", cmd->command, cmd->seq,
				 dash_app_license_state_name(app->license_state));
		return;
	}

	switch ((system_cmd_ops_t)cmd->command) {
	case SYS_CMD_NOP:
		break;

	case SYS_CMD_SET_SCREEN:
		REQUIRE_ARGS(1);
		if (cmd->args[0] >= skin->page_count) {
			ESP_LOGW(TAG, "SET_SCREEN %u out of range (skin has %u page(s))", cmd->args[0], skin->page_count);
			break;
		}
		ESP_LOGI(TAG, "SET_SCREEN %u", cmd->args[0]);
		skin_engine_show_page(skin, cmd->args[0]);
		break;

	case SYS_CMD_CYCLE_SCREEN: {
		REQUIRE_ARGS(1);
		if (skin->page_count == 0) {
			ESP_LOGW(TAG, "CYCLE_SCREEN with no pages loaded");
			break;
		}
		/* C's % keeps the sign of the dividend, so a negative delta needs the
		 * extra wrap to land back inside [0, page_count). */
		int count = skin->page_count;
		int delta = (int8_t)cmd->args[0];
		int next = ((int)skin->active_page + delta) % count;
		if (next < 0) {
			next += count;
		}
		ESP_LOGI(TAG, "CYCLE_SCREEN %+d: %u -> %d", delta, skin->active_page, next);
		skin_engine_show_page(skin, (uint8_t)next);
		break;
	}

	case SYS_CMD_SET_SKIN: {
		REQUIRE_ARGS(1);
		/* The name is wire input joined onto a path: skin_catalog is where
		 * "../x", "a/b" and friends get turned away. */
		char name[SKIN_CATALOG_NAME_MAX + 1];
		char dir[SKIN_DIR_MAX];
		if (skin_catalog_name_from_args(cmd->args, cmd->arg_len, name) != ESP_OK) {
			ESP_LOGW(TAG, "SET_SKIN (seq %u): invalid skin name", cmd->seq);
			break;
		}
		if (skin_catalog_resolve(app->skins_root, name, dir, sizeof(dir)) != ESP_OK) {
			ESP_LOGW(TAG, "SET_SKIN '%s': path under %s too long", name, app->skins_root);
			break;
		}
		ESP_LOGI(TAG, "SET_SKIN '%s' (seq %u)", name, cmd->seq);

		skin_staged_t staged;
		esp_err_t err = skin_engine_stage(dir, &staged);
		/* A skin missing from the card (or with no readable skin.json) falls
		 * back to the boot default, so a host mapping cars to skins can always
		 * land somewhere. A skin that is there but malformed is still
		 * rejected: that is a bug in the skin, not a missing one. */
		if (err == ESP_ERR_NOT_FOUND && app->default_skin[0] != '\0' && strcmp(app->default_skin, name) != 0) {
			ESP_LOGW(TAG, "SET_SKIN '%s' not found — loading the default '%s'", name, app->default_skin);
			snprintf(name, sizeof(name), "%s", app->default_skin);
			if (skin_catalog_resolve(app->skins_root, name, dir, sizeof(dir)) != ESP_OK) {
				ESP_LOGW(TAG, "SET_SKIN default '%s': path under %s too long — current skin kept", name,
						 app->skins_root);
				break;
			}
			err = skin_engine_stage(dir, &staged);
			if (err == ESP_ERR_NOT_FOUND) {
				ESP_LOGW(TAG, "SET_SKIN default '%s' not found either — no fallback, current skin kept", name);
				break;
			}
		}
		if (err != ESP_OK) {
			ESP_LOGW(TAG, "SET_SKIN '%s' rejected (%s) — current skin kept", name, esp_err_to_name(err));
			break;
		}
		commit_skin_switch(app, "SET_SKIN", &staged, false, name);
		break;
	}

	case SYS_CMD_RELOAD_SKIN: {
		ESP_LOGI(TAG, "RELOAD_SKIN %s (seq %u)", skin->skin_dir, cmd->seq);
		if (skin->skin_dir[0] == '\0') {
			ESP_LOGW(TAG, "RELOAD_SKIN: no skin to reload");
			break;
		}
		skin_staged_t staged;
		esp_err_t err = skin_engine_stage(skin->skin_dir, &staged);
		if (err != ESP_OK) {
			ESP_LOGW(TAG, "RELOAD_SKIN rejected (%s) — current skin kept", esp_err_to_name(err));
			break;
		}
		commit_skin_switch(app, "RELOAD_SKIN", &staged, true, NULL);
		break;
	}

	case SYS_CMD_SET_BACKLIGHT: {
		REQUIRE_ARGS(1);
		uint8_t pct = cmd->args[0];
		if (pct > 100) {
			ESP_LOGW(TAG, "SET_BACKLIGHT %u out of range, clamping to 100", pct);
			pct = 100;
		}
		/* Remembered whether or not this platform has a backlight, so a later
		 * skin switch restores what the host asked for rather than forcing
		 * the panel back on. */
		app->backlight_on = pct > 0;
		if (!app->hooks.set_backlight) {
			ESP_LOGI(TAG, "SET_BACKLIGHT %u%%: no backlight on this platform — ignored", pct);
			break;
		}
		/* The wire format is a percentage so it survives real dimming; the
		 * hook gets on/off, which is all the firmware's backlight pin does
		 * (dimming needs LEDC PWM, separate work). */
		if (pct > 0 && pct < 100) {
			ESP_LOGI(TAG, "SET_BACKLIGHT %u%%: no dimming, treating as full on", pct);
		}
		app->hooks.set_backlight(app->hooks.user, app->backlight_on);
		break;
	}

	case SYS_CMD_DEBUG_OVERLAY:
		REQUIRE_ARGS(1);
		/* No-op unless the render engine's debug build is on — render_debug.h
		 * stubs these out, so no #if is needed here. */
		switch (cmd->args[0]) {
		case 0:
			render_debug_overlay_set_visible(false);
			break;
		case 1:
			render_debug_overlay_set_visible(true);
			break;
		case 2:
			render_debug_overlay_toggle();
			break;
		default:
			ESP_LOGW(TAG, "DEBUG_OVERLAY: bad mode %u (0=hide 1=show 2=toggle)", cmd->args[0]);
			break;
		}
		break;

	case SYS_CMD_REBOOT:
		if (!app->hooks.reboot) {
			ESP_LOGI(TAG, "REBOOT (seq %u): nothing to restart on this platform — ignored", cmd->seq);
			break;
		}
		ESP_LOGW(TAG, "REBOOT requested by host (seq %u)", cmd->seq);
		app->hooks.reboot(app->hooks.user);
		break;

	case SYS_CMD_GET_INFO:
		if (!app->hooks.send_device_info) {
			ESP_LOGI(TAG, "GET_INFO (seq %u): no host link on this platform — ignored", cmd->seq);
			break;
		}
		app->hooks.send_device_info(app->hooks.user);
		break;

	case SYS_CMD_GET_CERT:
		if (!app->hooks.send_device_cert) {
			ESP_LOGI(TAG, "GET_CERT (seq %u): no host link on this platform — ignored", cmd->seq);
			break;
		}
		app->hooks.send_device_cert(app->hooks.user);
		break;

	case SYS_CMD_ENTER_UPDATE: {
		REQUIRE_ARGS(4);
		const uint32_t baud = (uint32_t)cmd->args[0] | ((uint32_t)cmd->args[1] << 8) | ((uint32_t)cmd->args[2] << 16) |
							  ((uint32_t)cmd->args[3] << 24);
		if (!app->hooks.enter_update) {
			ESP_LOGI(TAG, "ENTER_UPDATE %lu (seq %u): nothing to update on this platform — ignored",
					 (unsigned long)baud, cmd->seq);
			break;
		}
		ESP_LOGW(TAG, "ENTER_UPDATE at %lu baud requested by host (seq %u)", (unsigned long)baud, cmd->seq);
		app->hooks.enter_update(app->hooks.user, baud);
		break;
	}

	default:
		ESP_LOGW(TAG, "unknown system command 0x%02X (seq %u), ignored", cmd->command, cmd->seq);
		break;
	}

#undef REQUIRE_ARGS
}

void dash_app_fill_device_info(telemetry_device_info_t *out, const char *fw_version, uint8_t layout,
							   uint8_t running_slot, uint8_t flags) {
	memset(out, 0, sizeof(*out));
	out->proto_major = TELEM_PROTOCOL_MAJOR;
	out->proto_minor = TELEM_PROTOCOL_MINOR;
	out->skin_schema = (uint8_t)SKIN_SCHEMA_VERSION;
	out->layout = layout;
	out->running_slot = running_slot;
	out->flags = flags;
	if (fw_version) {
		/* memset left the padding and the terminator in place. */
		strncpy(out->fw_version, fw_version, sizeof(out->fw_version) - 1);
	}
}

uint8_t dash_app_license_state(cert_store_status_t store, license_result_t check) {
	switch (store) {
	case CERT_STORE_EMPTY:
		return TELEM_LICENSE_MISSING;
	case CERT_STORE_BAD_SIZE:
		return TELEM_LICENSE_BAD_LENGTH;
	case CERT_STORE_UNAVAILABLE:
		return TELEM_LICENSE_STORAGE_ERROR;
	case CERT_STORE_OK:
		break;
	default:
		return TELEM_LICENSE_VERIFY_ERROR;
	}

	switch (check) {
	case LICENSE_VALID:
		return TELEM_LICENSE_VALID;
	case LICENSE_BAD_LENGTH:
		return TELEM_LICENSE_BAD_LENGTH;
	case LICENSE_UNKNOWN_VERSION:
		return TELEM_LICENSE_UNKNOWN_VERSION;
	case LICENSE_UNKNOWN_KEY:
		return TELEM_LICENSE_UNKNOWN_KEY;
	case LICENSE_BAD_SIGNATURE:
		return TELEM_LICENSE_BAD_SIGNATURE;
	case LICENSE_WRONG_DEVICE:
		return TELEM_LICENSE_WRONG_DEVICE;
	default:
		return TELEM_LICENSE_VERIFY_ERROR;
	}
}

const char *dash_app_license_state_name(uint8_t state) {
	switch (state) {
	case TELEM_LICENSE_VALID:
		return "valid";
	case TELEM_LICENSE_MISSING:
		return "missing";
	case TELEM_LICENSE_BAD_LENGTH:
		return "bad_length";
	case TELEM_LICENSE_UNKNOWN_VERSION:
		return "unknown_version";
	case TELEM_LICENSE_UNKNOWN_KEY:
		return "unknown_key";
	case TELEM_LICENSE_BAD_SIGNATURE:
		return "bad_signature";
	case TELEM_LICENSE_WRONG_DEVICE:
		return "wrong_device";
	case TELEM_LICENSE_VERIFY_ERROR:
		return "verify_error";
	case TELEM_LICENSE_STORAGE_ERROR:
		return "storage_error";
	default:
		return "unknown";
	}
}

uint8_t dash_app_device_cert_frames(size_t cert_len) {
	if (cert_len == 0 || cert_len > (size_t)UINT8_MAX * TELEM_DEVCERT_DATA_MAX) {
		return 1;
	}
	return (uint8_t)((cert_len + TELEM_DEVCERT_DATA_MAX - 1) / TELEM_DEVCERT_DATA_MAX);
}

size_t dash_app_fill_device_cert(telemetry_device_cert_t *out, const uint8_t *cert, size_t cert_len, uint8_t part) {
	memset(out, 0, sizeof(*out));
	if (!cert || cert_len > (size_t)UINT8_MAX * TELEM_DEVCERT_DATA_MAX) {
		cert_len = 0;
	}
	if (part >= dash_app_device_cert_frames(cert_len)) {
		return 0;
	}
	if (cert_len == 0) {
		return TELEM_DEVCERT_HEADER_SIZE;
	}
	const size_t offset = (size_t)part * TELEM_DEVCERT_DATA_MAX;
	size_t n = cert_len - offset;
	if (n > TELEM_DEVCERT_DATA_MAX) {
		n = TELEM_DEVCERT_DATA_MAX;
	}
	out->part = part;
	out->parts = dash_app_device_cert_frames(cert_len);
	memcpy(out->data, cert + offset, n);
	return TELEM_DEVCERT_HEADER_SIZE + n;
}
