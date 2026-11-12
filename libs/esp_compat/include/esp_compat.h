/**
 * @file esp_compat.h
 * @brief Stubs for ESP-IDF types and macros used by the portable libraries
 *        (skin_engine, render_engine, dash_app) in desktop builds: the simulation and
 *        the host tests. Empty under ESP_PLATFORM.
 *
 * Define ESP_COMPAT_FROZEN_CLOCK to freeze esp_timer_get_time() at 0.
 */

#ifndef ESP_COMPAT_H
#define ESP_COMPAT_H

#ifndef ESP_PLATFORM

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* ── esp_err_t ────────────────────────────────────────────────────────────── */

typedef int esp_err_t;
#define ESP_OK              0
#define ESP_FAIL           -1
#define ESP_ERR_NO_MEM      0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE  0x104
#define ESP_ERR_NOT_FOUND   0x105
#define ESP_ERR_NOT_SUPPORTED 0x106

/* The names ESP-IDF prints for the codes above; anything else is reported as
 * unknown, which is also what ESP-IDF does for a code it has no entry for. */
static inline const char *esp_err_to_name(esp_err_t code) {
	switch (code) {
	case ESP_OK:
		return "ESP_OK";
	case ESP_FAIL:
		return "ESP_FAIL";
	case ESP_ERR_NO_MEM:
		return "ESP_ERR_NO_MEM";
	case ESP_ERR_INVALID_ARG:
		return "ESP_ERR_INVALID_ARG";
	case ESP_ERR_INVALID_STATE:
		return "ESP_ERR_INVALID_STATE";
	case ESP_ERR_INVALID_SIZE:
		return "ESP_ERR_INVALID_SIZE";
	case ESP_ERR_NOT_FOUND:
		return "ESP_ERR_NOT_FOUND";
	case ESP_ERR_NOT_SUPPORTED:
		return "ESP_ERR_NOT_SUPPORTED";
	default:
		return "UNKNOWN ERROR";
	}
}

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

#ifdef ESP_COMPAT_FROZEN_CLOCK
/* Always 0. The host tests define ESP_COMPAT_FROZEN_CLOCK: the render engine's
 * cost counters accumulate deltas of this, so a frozen clock keeps timings out
 * of the tests entirely — nothing to make them flaky on a loaded CI machine,
 * while the event counters stay meaningful. */
static inline int64_t esp_timer_get_time(void) { return 0; }
#else
/* Microseconds since an arbitrary origin. CLOCK_MONOTONIC, so it matches
 * esp_timer_get_time() semantics: never steps backwards, unaffected by
 * wall-clock changes. Used by the render engine's debug instrumentation. */
static inline int64_t esp_timer_get_time(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
#endif

#endif /* !ESP_PLATFORM */
#endif /* ESP_COMPAT_H */
