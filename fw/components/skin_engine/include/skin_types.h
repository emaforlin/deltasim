/**
 * @file skin_types.h
 * @brief Internal descriptor types for the skin_engine component.
 *
 * These structs are plain C with no LVGL or ESP-IDF dependencies, so they
 * can be compiled on the host (simulation / unit-test build) as well as on
 * the target firmware.
 */

#ifndef SKIN_TYPES_H
#define SKIN_TYPES_H

#include "skin_engine.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ── Capacity constants ────────────────────────────────────────────────── */

#define SKIN_MAX_NAME_LEN 64

/* ── Top-level skin descriptor ─────────────────────────────────────────── */

typedef struct {
	char name[SKIN_MAX_NAME_LEN];
	uint8_t widget_count;
} skin_desc_t;

#ifdef __cplusplus
}
#endif

#endif