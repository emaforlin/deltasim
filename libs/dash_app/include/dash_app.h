/**
 * @file dash_app.h
 * @brief System-command dispatch (TELEM_PKT_SYSTEM, 0x10), shared by the
 *        firmware and the simulation.
 *
 * Every opcode is handled here once: argument checks, the screen wrap-around,
 * SET_SKIN name validation and path resolution, and the whole skin switch —
 * stage, is-current, commit, refresh, persist. What only a platform can do
 * (drive a backlight, restart the chip, blank and resync a panel around a
 * switch) comes in through dash_app_hooks_t; a NULL hook means the platform
 * has no such thing.
 */

#ifndef DASH_APP_H
#define DASH_APP_H

#include <stdbool.h>

#include "render_engine.h"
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
} dash_app_t;

/**
 * @brief Fill in @p app. Reads no files and makes no LVGL calls.
 *
 * @param hooks  Copied; NULL for none at all.
 */
void dash_app_init(dash_app_t *app, skin_engine_t *skin, render_engine_t *render, const char *skins_root,
				   const dash_app_hooks_t *hooks);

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

#ifdef __cplusplus
}
#endif

#endif /* DASH_APP_H */
