#ifndef PREFLIGHT_PATTERN_H
#define PREFLIGHT_PATTERN_H

#include <stdint.h>

/* Fills a PREFLIGHT_PANEL_W x PREFLIGHT_PANEL_H RGB565 framebuffer: eight colour
 * bars, a white outline of 4 px, and `code` (4 digits) on a black box. */
void preflight_pattern_draw(uint16_t *fb, uint16_t code);

#endif
