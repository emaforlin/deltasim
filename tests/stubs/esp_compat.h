/**
 * @file esp_compat.h
 * @brief Stubs for ESP-IDF types and macros used by shared components
 *        (skin_engine, render_engine) in desktop / simulation builds.
 */

#ifndef ESP_COMPAT_H
#define ESP_COMPAT_H

#ifndef ESP_PLATFORM

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* ── esp_err_t ────────────────────────────────────────────────────────────── */

typedef int esp_err_t;
#define ESP_OK              0
#define ESP_FAIL           -1
#define ESP_ERR_NO_MEM      0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE  0x104
#define ESP_ERR_NOT_FOUND   0x105

/* ── Logging ──────────────────────────────────────────────────────────────── */

#define ESP_LOGI(tag, fmt, ...) printf("[I][%s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) printf("[W][%s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGE(tag, fmt, ...) fprintf(stderr, "[E][%s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) ((void)0)

/* ── heap_caps stubs ──────────────────────────────────────────────────────── */

#define MALLOC_CAP_SPIRAM 0

static inline void *heap_caps_malloc(size_t size, uint32_t caps) {
	(void)caps;
	return malloc(size);
}

static inline void heap_caps_free(void *ptr) { free(ptr); }

/* ── esp_timer stub ───────────────────────────────────────────────────────── */

/* Always 0: the render engine's cost counters accumulate deltas of this, so a
 * frozen clock keeps timings out of the tests entirely — nothing to make them
 * flaky on a loaded CI machine, while the event counters stay meaningful. */
static inline int64_t esp_timer_get_time(void) { return 0; }

#endif /* !ESP_PLATFORM */
#endif /* ESP_COMPAT_H */
