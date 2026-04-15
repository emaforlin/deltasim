/**
 * @file skin_assets.h
 * @brief Validation helpers for compiled font and image binary assets.
 *
 * Pure C, no LVGL or ESP-IDF dependencies — usable in host unit-test builds.
 *
 * Binary formats produced by the mdash-builder PC tool:
 *
 *   Font (.bin):
 *     Offset  Size  Field
 *     0       4     Magic: 'L','V','G','F'
 *     4       ...   lv_font_t struct data
 *
 *   Image (.bin):
 *     Offset  Size  Field
 *     0       4     Magic: 'L','V','G','I'
 *     4       2     Width  (uint16, little-endian)
 *     6       2     Height (uint16, little-endian)
 *     8       w*h*2 RGB565 pixel data (little-endian per pixel)
 */

#ifndef SKIN_ASSETS_H
#define SKIN_ASSETS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Expected first 4 bytes of a compiled font binary ("LVGF"). */
#define SKIN_FONT_MAGIC_0 'L'
#define SKIN_FONT_MAGIC_1 'V'
#define SKIN_FONT_MAGIC_2 'G'
#define SKIN_FONT_MAGIC_3 'F'

/** Expected first 4 bytes of a compiled image binary ("LVGI"). */
#define SKIN_IMAGE_MAGIC_0 'L'
#define SKIN_IMAGE_MAGIC_1 'V'
#define SKIN_IMAGE_MAGIC_2 'G'
#define SKIN_IMAGE_MAGIC_3 'I'

/** Minimum buffer length to hold the full image header (magic + w + h). */
#define SKIN_IMAGE_HEADER_SIZE 8U

/** Minimum buffer length to check font magic. */
#define SKIN_FONT_HEADER_SIZE  4U

/**
 * @brief Check whether a buffer starts with the font magic bytes ("LVGF").
 *
 * @param buf  Pointer to the start of the binary buffer.
 * @param len  Number of bytes available in @p buf.
 * @return true  if the magic is present.
 * @return false if @p buf is NULL, @p len < 4, or the magic doesn't match.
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
 * The fields are stored at offsets 4 (width) and 6 (height), each as a
 * 2-byte little-endian unsigned integer.
 *
 * @param buf    Buffer containing at least SKIN_IMAGE_HEADER_SIZE bytes.
 * @param len    Buffer length.
 * @param w_out  Pointer to receive the width in pixels.
 * @param h_out  Pointer to receive the height in pixels.
 * @return true  on success (magic valid, buf large enough).
 * @return false otherwise.
 */
bool skin_image_read_dims(const uint8_t *buf, size_t len,
                          uint16_t *w_out, uint16_t *h_out);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_ASSETS_H */
