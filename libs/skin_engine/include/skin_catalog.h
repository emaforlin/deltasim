/**
 * @file skin_catalog.h
 * @brief Skin naming, path resolution and boot-skin persistence.
 *
 * A skin is addressed by the name of its directory under a *skins root*
 * (firmware: /sdcard/skins). This module is the boundary between that name —
 * which arrives over the wire in SYS_CMD_SET_SKIN — and the filesystem, so it
 * is where hostile input (`../../etc`, `a/b`, control bytes) gets rejected.
 *
 * Pure C: stdio, dirent and stat only. No LVGL, no FreeRTOS, so it builds and
 * is unit-tested on the host (tests/skin_engine/test_skin_catalog.c).
 *
 * See docs/architecture/skin-switch.md (Names, .active and boot).
 */

#ifndef SKIN_CATALOG_H
#define SKIN_CATALOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
#include "esp_compat.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Longest skin name, in bytes. Matches the SET_SKIN wire argument width. */
#define SKIN_CATALOG_NAME_MAX 32

/** File under the skins root holding the name of the skin to boot. */
#define SKIN_CATALOG_ACTIVE_FILE ".active"

/**
 * @brief Whether @p name is acceptable as a skin directory name.
 *
 * Accepted: 1..SKIN_CATALOG_NAME_MAX characters from [A-Za-z0-9 _.-], not
 * starting with '.' (rules out ".", ".." and hidden entries such as .active),
 * and neither starting nor ending with a space, nor ending with '.'.
 *
 * The last two rules exist because FAT silently strips trailing spaces and
 * dots: "dark " would open the "dark" directory while comparing unequal to it,
 * and could be persisted as a name that never matches what is on disk.
 */
bool skin_catalog_name_valid(const char *name);

/**
 * @brief Decode the argument of a SYS_CMD_SET_SKIN command into a name.
 *
 * The name ends at the first NUL within @p arg_len, or at @p arg_len, so both
 * the NUL-padded char[32] form and the exact-length form are accepted.
 *
 * @param args     Command argument bytes (telemetry_command_t.args).
 * @param arg_len  Number of valid bytes in @p args.
 * @param out      Receives the NUL-terminated name.
 * @return ESP_OK; ESP_ERR_INVALID_SIZE if @p arg_len is 0 or the name is longer
 *         than SKIN_CATALOG_NAME_MAX; ESP_ERR_INVALID_ARG for a NULL pointer, an
 *         empty name (leading NUL) or a name failing skin_catalog_name_valid().
 */
esp_err_t skin_catalog_name_from_args(const uint8_t *args, uint8_t arg_len, char out[SKIN_CATALOG_NAME_MAX + 1]);

/**
 * @brief Build "<root>/<name>".
 *
 * @return ESP_OK; ESP_ERR_INVALID_ARG for an invalid name or empty root;
 *         ESP_ERR_INVALID_SIZE if the result does not fit in @p out_len
 *         (nothing truncated is ever returned as success).
 */
esp_err_t skin_catalog_resolve(const char *root, const char *name, char *out, size_t out_len);

/**
 * @brief The skin's name as messages show it: the last component of @p path.
 *
 * Splits on '/' and '\' (the simulation's --skin can be a Windows path) and
 * ignores trailing separators: "a/b/dark/" -> "dark". Not validated against
 * skin_catalog_name_valid(); a component longer than SKIN_CATALOG_NAME_MAX is
 * truncated. A NULL or empty @p path gives "".
 */
void skin_catalog_basename(const char *path, char out[SKIN_CATALOG_NAME_MAX + 1]);

/**
 * @brief Whether "<root>/<name>/skin.json" exists. False for an invalid name.
 */
bool skin_catalog_exists(const char *root, const char *name);

/**
 * @brief Read the persisted skin name from "<root>/.active".
 *
 * Surrounding whitespace (including the trailing newline) is trimmed and the
 * result re-validated, so a hand-edited or corrupt file is rejected rather
 * than trusted.
 *
 * @return ESP_OK; ESP_ERR_NOT_FOUND if the file does not exist;
 *         ESP_ERR_INVALID_ARG / ESP_ERR_INVALID_SIZE for unusable contents.
 */
esp_err_t skin_catalog_read_active(const char *root, char out[SKIN_CATALOG_NAME_MAX + 1]);

/**
 * @brief Persist @p name to "<root>/.active".
 *
 * Writes "<root>/.active.tmp" first, then replaces the old file. FatFS
 * rename() fails when the target exists, so the old file is unlinked in
 * between — a power cut in that window leaves no .active, which boot handles
 * as "not persisted", never a half-written name.
 *
 * @return ESP_OK; ESP_ERR_INVALID_ARG for an invalid name; ESP_FAIL on I/O error.
 */
esp_err_t skin_catalog_write_active(const char *root, const char *name);

/**
 * @brief Choose the skin to load at boot.
 *
 * First candidate that exists (skin_catalog_exists()) wins:
 *   1. the name persisted in "<root>/.active";
 *   2. @p preferred_default (may be NULL);
 *   3. the alphabetically first valid directory under @p root holding a
 *      skin.json.
 *
 * @return ESP_OK with the name in @p out; ESP_ERR_NOT_FOUND if no candidate
 *         qualifies (including an unreadable root); ESP_ERR_INVALID_ARG for
 *         NULL arguments.
 */
esp_err_t skin_catalog_select_boot(const char *root, const char *preferred_default,
								   char out[SKIN_CATALOG_NAME_MAX + 1]);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_CATALOG_H */
