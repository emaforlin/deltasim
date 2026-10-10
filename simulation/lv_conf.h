/**
 * @file lv_conf.h
 * @brief Desktop / simulation LVGL configuration.
 *
 * Wraps the firmware lv_conf.h and overrides display-driver settings
 * so the simulation uses the SDL backend instead of the RGB LCD driver.
 */

/* Override BEFORE including the shared config */
#define LV_USE_SDL 1

#include "../libs/lv_conf/lv_conf.h"

/* The shared config set LV_USE_SDL to 0 inside a #define, so the
   preprocessor kept that value.  Force-reset it here. */
#undef LV_USE_SDL
#define LV_USE_SDL 1

#define LV_SDL_INCLUDE_PATH     <SDL2/SDL.h>
#define LV_SDL_RENDER_MODE      LV_DISPLAY_RENDER_MODE_DIRECT
#define LV_SDL_BUF_COUNT        1
#define LV_SDL_ACCELERATED      1
#define LV_SDL_FULLSCREEN       0
#define LV_SDL_DIRECT_EXIT      1
#define LV_SDL_MOUSEWHEEL_MODE  LV_SDL_MOUSEWHEEL_MODE_ENCODER
