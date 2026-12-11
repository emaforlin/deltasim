#pragma once

#include <stdbool.h>

/* A stand-in for the product's lvgl_port, which needs LVGL. The preflight has no LVGL: it
 * keeps rgb_lcd_port.c linking, and that driver calls only this function. */
bool lvgl_port_notify_rgb_vsync(void);
