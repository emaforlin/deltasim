#include "skin_assets.h"

bool skin_font_magic_valid(const uint8_t *buf, size_t len) {
    if (!buf || len < SKIN_FONT_HEADER_SIZE) {
        return false;
    }
    return buf[0] == (uint8_t)SKIN_FONT_MAGIC_0 &&
           buf[1] == (uint8_t)SKIN_FONT_MAGIC_1 &&
           buf[2] == (uint8_t)SKIN_FONT_MAGIC_2 &&
           buf[3] == (uint8_t)SKIN_FONT_MAGIC_3;
}

bool skin_image_magic_valid(const uint8_t *buf, size_t len) {
    if (!buf || len < SKIN_IMAGE_HEADER_SIZE) {
        return false;
    }
    return buf[0] == (uint8_t)SKIN_IMAGE_MAGIC_0 &&
           buf[1] == (uint8_t)SKIN_IMAGE_MAGIC_1 &&
           buf[2] == (uint8_t)SKIN_IMAGE_MAGIC_2 &&
           buf[3] == (uint8_t)SKIN_IMAGE_MAGIC_3;
}

bool skin_image_read_dims(const uint8_t *buf, size_t len,
                          uint16_t *w_out, uint16_t *h_out) {
    if (!buf || len < SKIN_IMAGE_HEADER_SIZE || !w_out || !h_out) {
        return false;
    }
    if (!skin_image_magic_valid(buf, len)) {
        return false;
    }
    /* Little-endian: byte[4] is LSB, byte[5] is MSB */
    *w_out = (uint16_t)((uint16_t)buf[4] | ((uint16_t)buf[5] << 8));
    *h_out = (uint16_t)((uint16_t)buf[6] | ((uint16_t)buf[7] << 8));
    return true;
}
