/**
 * @file skin_assets.h
 * @brief Validation helpers for compiled font and image binary assets.
 *
 *
 *   Font (.bin, LVGL 9 format):
 *     Offset  Size  Field
 *     0       4     Length of head section (uint32)
 *     4       4     Magic: 'h','e','a','d'
 *     8       ...   font_header_bin_t struct data
 *
 *   Image (.bin, LVGL 9 format):
 *     Offset  Size  Field
 *     0       1     Magic: 0x19
 *     1       1     Color format
 *     2       2     Flags
 *     4       2     Width  (uint16, little-endian)
 *     6       2     Height (uint16, little-endian)
 *     8       2     Stride
 *     10      2     Reserved
 *     12      ...   Pixel data
 *
 * Note: Fonts remain unchanged here, assuming LVGF is custom or LVGL 8
 * compatible format.
 */

#ifndef SKIN_ASSETS_H
#define SKIN_ASSETS_H

#include "skin_engine.h"
#include "skin_types.h"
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

/** Expected magic string for LVGL 9 font binary (starts at offset 4). */
#define SKIN_FONT_MAGIC_0 'h'
#define SKIN_FONT_MAGIC_1 'e'
#define SKIN_FONT_MAGIC_2 'a'
#define SKIN_FONT_MAGIC_3 'd'

/** Expected first byte of a compiled image binary (LVGL 9 magic). */
#define SKIN_IMAGE_MAGIC 0x19

/** Minimum buffer length to hold the full image header in LVGL 9. */
#define SKIN_IMAGE_HEADER_SIZE 12U

/** Minimum buffer length to check font magic (4 bytes length + 4 bytes "head").
 */
#define SKIN_FONT_HEADER_SIZE 8U

/** Maximum allowed asset file size (2 MiB). */
#define SKIN_ASSET_MAX_SIZE (2U * 1024U * 1024U)

/**
 * @brief Check whether a buffer contains the font magic bytes ("head" at offset
 * 4).
 *
 * @param buf  Pointer to the start of the binary buffer.
 * @param len  Number of bytes available in @p buf.
 * @return true  if the magic is present.
 * @return false if @p buf is NULL, @p len < 8, or the magic doesn't match.
 */
bool skin_font_magic_valid(const uint8_t *buf, size_t len);

/**
 * @brief Check whether a buffer starts with the image magic bytes ("LVGI").
 *
 * @param buf  Pointer to the start of the binary buffer.
 * @param len  Number of bytes available in @p buf.
 * @return true  if the magic is present and @p len >= SKIN_IMAGE_HEADER_SIZE.
 * @return false otherwise.
 */
bool skin_image_magic_valid(const uint8_t *buf, size_t len);

/**
 * @brief Read width and height from an image binary header.
 *
 * The fields for LVGL 9 image binaries are stored at offsets 4 (width) and
 * 6 (height), each as a 2-byte little-endian unsigned integer.
 *
 * @param buf    Buffer containing at least SKIN_IMAGE_HEADER_SIZE bytes.
 * @param len    Buffer length.
 * @param w_out  Pointer to receive the width in pixels.
 * @param h_out  Pointer to receive the height in pixels.
 * @return true  on success (magic valid, buf large enough).
 * @return false otherwise.
 */
bool skin_image_read_dims(const uint8_t *buf, size_t len, uint16_t *w_out,
						  uint16_t *h_out);

/**
 * @brief Search an asset registry for an entry matching @p path.
 *
 * Scans the first @p count elements of @p assets for an exact path match.
 * Safe to call with @p assets == NULL when @p count == 0.
 *
 * @param assets  Array of skin_asset_t descriptors.
 * @param count   Number of valid entries in @p assets.
 * @param path    NUL-terminated relative path to search for.
 * @return Index >= 0 of the matching entry, or -1 if not found.
 */
int skin_asset_find(const skin_asset_t *assets, size_t count, const char *path);

/**
 * @brief Load one binary asset from the SD card into PSRAM.
 *
 * Steps performed:
 *   1. Builds the full path: @p skin_dir / @p rel_path.
 *   2. Opens the file; validates size (>= header size, <= SKIN_ASSET_MAX_SIZE).
 *   3. Allocates a PSRAM buffer with heap_caps_malloc(MALLOC_CAP_SPIRAM) and
 *      reads the entire file into it.
 *   4. Validates the magic header according to @p type.
 *   5. For images: reads width/height into runtime->img_dsc.
 *   6. Stores buffer pointer, size, path, and type in @p runtime.
 *
 * On any error all open handles and partial allocations are released before
 * returning.
 *
 * @param skin_dir  Absolute base directory (e.g. "/sdcard/skins/default").
 * @param rel_path  Path to the binary file relative to @p skin_dir.
 * @param type      SKIN_ASSET_FONT or SKIN_ASSET_IMAGE.
 * @param runtime   Pre-allocated output struct; populated on success.
 * @return ESP_OK on success, ESP_ERR_INVALID_ARG / ESP_ERR_NOT_FOUND /
 *         ESP_ERR_INVALID_SIZE / ESP_ERR_NO_MEM / ESP_FAIL on error.
 */
esp_err_t skin_asset_load(const char *skin_dir, const char *rel_path,
						  skin_asset_type_t type,
						  skin_asset_runtime_t *runtime);

/**
 * @brief Release the PSRAM buffer associated with a runtime asset.
 *
 * Safe to call when @p runtime->psram_buf is already NULL (no-op).
 * Sets psram_buf to NULL and size to 0 after freeing.
 *
 * @param runtime  The asset entry to free.
 */
void skin_asset_free(skin_asset_runtime_t *runtime);

/**
 * @brief Short, human-readable reason for a failed skin load, for the error
 *        screen: "missing file", "corrupt asset", ... Never NULL.
 *
 * @param err  What skin_engine_load_assets() / skin_engine_build_ui() returned.
 */
const char *skin_engine_load_error_str(esp_err_t err);

/**
 * @brief The same for a skin whose skin.json could not be staged: "missing
 *        skin.json", "invalid skin.json", ... Never NULL.
 *
 * @param err  What skin_engine_stage() returned.
 */
const char *skin_engine_stage_error_str(esp_err_t err);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_ASSETS_H */