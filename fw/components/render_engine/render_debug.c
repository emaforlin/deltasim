#include "render_debug.h"

#if RENDER_ENGINE_DEBUG

#include "lvgl.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#else
#include "esp_compat.h"
#endif

static const char *TAG = "render_debug";

#define OVERLAY_REFRESH_MS 250

/* Table columns, in characters. The panel uses a monospaced font (see
 * render_debug_overlay_create) so these widths are what actually line up on
 * screen. The name column truncates: keys run up to RENDER_MAX_NAME_LEN and a
 * single long one would otherwise shove every later column out of alignment. */
#define COL_NAME 28
#define COL_VALUE (RENDER_MAX_TEXT_LEN - 1)
#define COL_MARK 3
#define COL_TOTAL (COL_NAME + 1 + COL_VALUE + 1 + COL_MARK)

/* Panel is sized to the table so no row wraps: unscii_8 advances 8 px per
 * glyph (adv_w 128 in 1/16 px), plus padding, border and scrollbar room. */
#define OVERLAY_WIDTH (COL_TOTAL * 8 + 24)
/* Sized for a full table: RENDER_MAX_BINDINGS rows of COL_TOTAL chars, plus
 * headings. */
#define OVERLAY_TEXT_BUF 4096

/* Active-screen bindings are shown in place: a pink outline around the widget
 * itself. Outline is a free style channel — the skin builder never sets one —
 * so the highlight cannot clobber skin styling. */
#define HIGHLIGHT_COLOR 0xFF69B4
#define HIGHLIGHT_WIDTH 2

static struct {
	lv_obj_t *panel;
	lv_obj_t *label;
	render_engine_t *engine;
	uint32_t prev_counts[RENDER_MAX_BINDINGS];
	bool highlighted[RENDER_MAX_BINDINGS];
	uint32_t prev_total;
	uint32_t prev_tick;
} s_overlay;

/* Writes styles only on transitions: restyling every bound widget at 4 Hz would
 * invalidate and redraw them continuously — exactly the load this tool exists
 * to diagnose. */
static void set_highlight(size_t idx, render_target_t target, bool on) {
	if (idx >= RENDER_MAX_BINDINGS || !target || s_overlay.highlighted[idx] == on) {
		return;
	}

	lv_obj_t *obj = (lv_obj_t *)target;
	if (on) {
		lv_obj_set_style_outline_color(obj, lv_color_hex(HIGHLIGHT_COLOR), LV_PART_MAIN);
		lv_obj_set_style_outline_width(obj, HIGHLIGHT_WIDTH, LV_PART_MAIN);
		lv_obj_set_style_outline_pad(obj, 1, LV_PART_MAIN);
		lv_obj_set_style_outline_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
	} else {
		lv_obj_set_style_outline_opa(obj, LV_OPA_TRANSP, LV_PART_MAIN);
	}

	s_overlay.highlighted[idx] = on;
}

static bool screen_is_registered(const render_engine_t *e, render_target_t screen) {
	for (uint8_t i = 0; i < e->screen_count; i++) {
		if (e->screens[i].obj == screen) {
			return true;
		}
	}
	return false;
}

static void appendf(char *buf, size_t cap, size_t *len, const char *fmt, ...) {
	if (*len >= cap - 1) {
		return;
	}
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf + *len, cap - *len, fmt, ap);
	va_end(ap);
	if (n > 0) {
		*len += ((size_t)n < cap - *len) ? (size_t)n : (cap - *len - 1);
	}
}

static void append_row(char *buf, size_t cap, size_t *len, const render_binding_t *b, bool hit, bool indent) {
	/* Indent is folded into the name cell rather than being a column of its
	 * own, so grouped and ungrouped rows share one column layout. snprintf
	 * truncates to the cell width for free. */
	char name[COL_NAME + 1];
	snprintf(name, sizeof(name), "%s%s", indent ? "  " : "", b->name ? b->name : "?");

	appendf(buf, cap, len, "%-*s %-*s %s\n", COL_NAME, name, COL_VALUE, b->cache, hit ? "(*)" : "");
}

/* Emitted lazily so the "everything is on the active screen" case does not show
 * a header over an empty table. */
static void append_header(char *buf, size_t cap, size_t *len, bool *done) {
	if (*done) {
		return;
	}
	appendf(buf, cap, len, "%-*s %-*s %s\n", COL_NAME, "binding", COL_VALUE, "value", "chg");
	*done = true;
}

static void refresh_cb(lv_timer_t *timer) {
	LV_UNUSED(timer);

	const render_engine_t *e = s_overlay.engine;
	if (!e || !s_overlay.label) {
		return;
	}

	static char buf[OVERLAY_TEXT_BUF];
	size_t len = 0;

	render_target_t active = (render_target_t)lv_screen_active();

	/* Pass 1: snapshot the counters, and show active-screen changes in place.
	 * Runs whether or not the panel is visible — the outlines belong to debug
	 * mode itself, the panel only adds the list of what they cannot show.
	 * The change flags are kept so the text pass can still read them after
	 * prev_counts has been updated. */
	static bool hits[RENDER_MAX_BINDINGS];
	uint32_t total = 0;
	size_t active_count = 0;

	for (size_t i = 0; i < e->count; i++) {
		const render_binding_t *b = &e->bindings[i];
		total += b->update_count;
		hits[i] = b->update_count != s_overlay.prev_counts[i];
		s_overlay.prev_counts[i] = b->update_count;

		bool on_active = b->screen == active;
		if (on_active) {
			active_count++;
		}
		/* Also clears bindings that left the active screen. */
		set_highlight(i, b->target, hits[i] && on_active);
	}

	uint32_t now = lv_tick_get();
	uint32_t elapsed = now - s_overlay.prev_tick;
	uint32_t per_sec = (elapsed > 0) ? ((total - s_overlay.prev_total) * 1000u) / elapsed : 0;
	s_overlay.prev_total = total;
	s_overlay.prev_tick = now;

	/* Counters and outlines are up to date; the text below is panel-only.
	 * Bookkeeping stays above this point so upd/s is not averaged over the
	 * whole time the panel spent hidden. */
	if (lv_obj_has_flag(s_overlay.panel, LV_OBJ_FLAG_HIDDEN)) {
		return;
	}

	/* Summary block: labels in one column so the values line up under each
	 * other. Plain ASCII throughout — unscii has no glyphs beyond it. */
	appendf(buf, sizeof(buf), &len, "%-9s %s\n", "screen", render_engine_screen_name(e, active));
	appendf(buf, sizeof(buf), &len, "%-9s %u/%d\n", "bindings", (unsigned)e->count, RENDER_MAX_BINDINGS);
	appendf(buf, sizeof(buf), &len, "%-9s %u\n", "dropped", (unsigned)e->dropped);
	appendf(buf, sizeof(buf), &len, "%-9s %u\n\n", "upd/s", (unsigned)per_sec);
	appendf(buf, sizeof(buf), &len, "pink outline = changed, on active screen\n\n");

	/* Pass 2: list background bindings only — the ones no pink box can show.
	 * With more than two screens "background" is ambiguous, so group by screen. */
	bool grouped = e->screen_count > 2;
	bool header_done = false;
	size_t listed = 0;

	for (uint8_t s = 0; s < e->screen_count; s++) {
		render_target_t screen = e->screens[s].obj;
		if (screen == active) {
			continue;
		}

		bool heading_done = !grouped;
		for (size_t i = 0; i < e->count; i++) {
			if (e->bindings[i].screen != screen) {
				continue;
			}
			append_header(buf, sizeof(buf), &len, &header_done);
			if (!heading_done) {
				appendf(buf, sizeof(buf), &len, "%s\n", e->screens[s].name);
				heading_done = true;
			}
			append_row(buf, sizeof(buf), &len, &e->bindings[i], hits[i], grouped);
			listed++;
		}
	}

	/* Bindings whose screen was never registered would otherwise vanish now
	 * that the list is filtered by screen. */
	bool orphan_heading_done = false;
	for (size_t i = 0; i < e->count; i++) {
		const render_binding_t *b = &e->bindings[i];
		if (b->screen == active || screen_is_registered(e, b->screen)) {
			continue;
		}
		append_header(buf, sizeof(buf), &len, &header_done);
		if (!orphan_heading_done) {
			appendf(buf, sizeof(buf), &len, "unregistered screen\n");
			orphan_heading_done = true;
		}
		append_row(buf, sizeof(buf), &len, b, hits[i], true);
		listed++;
	}

	if (listed == 0) {
		appendf(buf, sizeof(buf), &len, "all %u binding(s) on the active screen\n", (unsigned)active_count);
	}

	lv_label_set_text(s_overlay.label, buf);
}

void render_debug_overlay_create(render_engine_t *engine) {
	if (!engine) {
		return;
	}

	s_overlay.engine = engine;

	if (s_overlay.panel) {
		render_debug_overlay_set_visible(true);
		return;
	}

	lv_obj_t *panel = lv_obj_create(lv_layer_top());
	/* Grows with the background list instead of always covering 94% of the
	 * height — the dash underneath is where the pink boxes appear. */
	lv_obj_set_width(panel, OVERLAY_WIDTH);
	lv_obj_set_height(panel, LV_SIZE_CONTENT);
	lv_obj_set_style_max_height(panel, lv_pct(94), 0);
	lv_obj_align(panel, LV_ALIGN_LEFT_MID, 8, 0);
	lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(panel, LV_OPA_70, 0);
	lv_obj_set_style_border_color(panel, lv_color_white(), 0);
	lv_obj_set_style_border_width(panel, 1, 0);
	lv_obj_set_style_radius(panel, 4, 0);
	lv_obj_set_style_pad_all(panel, 6, 0);
	lv_obj_set_style_text_color(panel, lv_color_white(), 0);
	/* The table is aligned with space padding, which only holds in a
	 * monospaced font — the inherited Montserrat default is proportional.
	 * Guarded so the overlay degrades to ragged columns rather than failing to
	 * build if the font is ever switched off in lv_conf.h. */
#if LV_FONT_UNSCII_8
	lv_obj_set_style_text_font(panel, &lv_font_unscii_8, 0);
#endif
	lv_obj_set_scroll_dir(panel, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_AUTO);

	lv_obj_t *label = lv_label_create(panel);
	lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_CLIP);
	lv_obj_set_width(label, lv_pct(100));
	lv_label_set_text(label, "");

	s_overlay.panel = panel;
	s_overlay.label = label;
	s_overlay.prev_total = 0;
	s_overlay.prev_tick = lv_tick_get();
	memset(s_overlay.prev_counts, 0, sizeof(s_overlay.prev_counts));
	memset(s_overlay.highlighted, 0, sizeof(s_overlay.highlighted));

	lv_timer_create(refresh_cb, OVERLAY_REFRESH_MS, NULL);

	ESP_LOGI(TAG, "Binding overlay created (%u binding(s), refresh %d ms)", (unsigned)engine->count,
			 OVERLAY_REFRESH_MS);
}

void render_debug_overlay_set_visible(bool visible) {
	if (!s_overlay.panel) {
		return;
	}
	if (visible) {
		lv_obj_remove_flag(s_overlay.panel, LV_OBJ_FLAG_HIDDEN);
	} else {
		lv_obj_add_flag(s_overlay.panel, LV_OBJ_FLAG_HIDDEN);
	}
}

void render_debug_overlay_toggle(void) {
	if (!s_overlay.panel) {
		return;
	}
	render_debug_overlay_set_visible(lv_obj_has_flag(s_overlay.panel, LV_OBJ_FLAG_HIDDEN));
}

#else /* !RENDER_ENGINE_DEBUG */

/* ISO C forbids an empty translation unit. */
typedef int render_debug_disabled_t;

#endif /* RENDER_ENGINE_DEBUG */
