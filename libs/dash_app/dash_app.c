#include "dash_app.h"

#include "render_debug.h"
#include "skin_catalog.h"
#include <stdint.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#else
#include "esp_compat.h"
#endif

static const char *TAG = "DASH_APP";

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

void dash_app_dispatch(dash_app_t *app, const telemetry_command_t *cmd) {
	skin_engine_t *skin = app->skin;
#define REQUIRE_ARGS(n)                                                                                                \
	if (cmd->arg_len < (n)) {                                                                                          \
		ESP_LOGW(TAG, "system cmd 0x%02X (seq %u): expected %d arg(s), got %u", cmd->command, cmd->seq, (int)(n),      \
				 cmd->arg_len);                                                                                        \
		return;                                                                                                        \
	}

	switch ((system_cmd_ops_t)cmd->command) {
	case SYS_CMD_NOP:
		break;

	case SYS_CMD_SET_SCREEN:
		REQUIRE_ARGS(1);
		if (cmd->args[0] >= skin->screen_count) {
			ESP_LOGW(TAG, "SET_SCREEN %u out of range (skin has %u screen(s))", cmd->args[0], skin->screen_count);
			break;
		}
		ESP_LOGI(TAG, "SET_SCREEN %u", cmd->args[0]);
		skin_engine_show_screen(skin, cmd->args[0]);
		break;

	case SYS_CMD_CYCLE_SCREEN: {
		REQUIRE_ARGS(1);
		if (skin->screen_count == 0) {
			ESP_LOGW(TAG, "CYCLE_SCREEN with no screens loaded");
			break;
		}
		/* C's % keeps the sign of the dividend, so a negative delta needs the
		 * extra wrap to land back inside [0, screen_count). */
		int count = skin->screen_count;
		int delta = (int8_t)cmd->args[0];
		int next = ((int)skin->active_screen + delta) % count;
		if (next < 0) {
			next += count;
		}
		ESP_LOGI(TAG, "CYCLE_SCREEN %+d: %u -> %d", delta, skin->active_screen, next);
		skin_engine_show_screen(skin, (uint8_t)next);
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

	default:
		ESP_LOGW(TAG, "unknown system command 0x%02X (seq %u), ignored", cmd->command, cmd->seq);
		break;
	}

#undef REQUIRE_ARGS
}
