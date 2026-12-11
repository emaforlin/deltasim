#ifndef PREFLIGHT_REPORT_H
#define PREFLIGHT_REPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PREFLIGHT_FLASH_MIN_MB 16
#define PREFLIGHT_PSRAM_MIN_MB 8
#define PREFLIGHT_PANEL_W 1024
#define PREFLIGHT_PANEL_H 600
#define PREFLIGHT_LINE_MAX 160

typedef enum {
	PREFLIGHT_EXPANDER_NONE,
	PREFLIGHT_EXPANDER_OK,
	PREFLIGHT_EXPANDER_OTHER,
} preflight_expander_t;

enum {
	PREFLIGHT_FAIL_FLASH = 1 << 0,
	PREFLIGHT_FAIL_PSRAM = 1 << 1,
	PREFLIGHT_FAIL_EXPANDER = 1 << 2,
	PREFLIGHT_FAIL_TOUCH = 1 << 3,
	PREFLIGHT_FAIL_PANEL = 1 << 4,
};

typedef struct {
	uint32_t flash_bytes, psram_bytes; /* 0 = not found */
	preflight_expander_t expander;
	bool touch;                /* a GT911 answered with its product id */
	uint16_t panel_w, panel_h; /* from the GT911; ignored when !touch */
	uint16_t code;             /* 1000..9999; ignored on a failure */
} preflight_facts_t;

/* The failed checks, as a mask of PREFLIGHT_FAIL_*. 0 is a pass. */
uint32_t preflight_failures(const preflight_facts_t *facts);

/* Writes the result line without a line ending. Returns its length, or -1 if it
 * does not fit in `size` bytes (terminator included). */
int preflight_format_line(const preflight_facts_t *facts, char *buf, size_t size);

#endif
