#include "preflight_report.h"

#include <stdio.h>

#define MB (1024u * 1024u)

uint32_t preflight_failures(const preflight_facts_t *facts)
{
	uint32_t fail = 0;

	if (facts->flash_bytes / MB < PREFLIGHT_FLASH_MIN_MB) {
		fail |= PREFLIGHT_FAIL_FLASH;
	}
	if (facts->psram_bytes / MB < PREFLIGHT_PSRAM_MIN_MB) {
		fail |= PREFLIGHT_FAIL_PSRAM;
	}
	if (facts->expander != PREFLIGHT_EXPANDER_OK) {
		fail |= PREFLIGHT_FAIL_EXPANDER;
	}
	if (!facts->touch) {
		fail |= PREFLIGHT_FAIL_TOUCH;
	} else if (facts->panel_w != PREFLIGHT_PANEL_W || facts->panel_h != PREFLIGHT_PANEL_H) {
		fail |= PREFLIGHT_FAIL_PANEL;
	}
	return fail;
}

int preflight_format_line(const preflight_facts_t *facts, char *buf, size_t size)
{
	static const struct {
		uint32_t bit;
		const char *name;
	} names[] = {
		{PREFLIGHT_FAIL_FLASH, "flash"},
		{PREFLIGHT_FAIL_PSRAM, "psram"},
		{PREFLIGHT_FAIL_EXPANDER, "expander"},
		{PREFLIGHT_FAIL_TOUCH, "touch"},
		{PREFLIGHT_FAIL_PANEL, "panel"},
	};
	const uint32_t fail = preflight_failures(facts);
	char failed[48];
	size_t flen = 0;
	char panel[16] = "-";
	char code[8] = "-";
	const char *expander = "-";

	failed[0] = '\0';
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (fail & names[i].bit) {
			flen += (size_t)snprintf(failed + flen, sizeof(failed) - flen, "%s%s", flen ? "," : "", names[i].name);
		}
	}
	if (!fail) {
		snprintf(failed, sizeof(failed), "none");
		snprintf(code, sizeof(code), "%04u", (unsigned)facts->code);
	}
	if (facts->touch) {
		snprintf(panel, sizeof(panel), "%ux%u", (unsigned)facts->panel_w, (unsigned)facts->panel_h);
	}
	if (facts->expander == PREFLIGHT_EXPANDER_OK) {
		expander = "OK";
	} else if (facts->expander == PREFLIGHT_EXPANDER_OTHER) {
		expander = "OTHER";
	}

	int n = snprintf(buf, size, "PREFLIGHT v=1 result=%s fail=%s flash=%u psram=%u touch=%s expander=%s panel=%s code=%s",
			 fail ? "FAIL" : "PASS", failed, (unsigned)(facts->flash_bytes / MB), (unsigned)(facts->psram_bytes / MB),
			 facts->touch ? "GT911" : "-", expander, panel, code);
	if (n < 0 || (size_t)n >= size) {
		return -1;
	}
	return n;
}
