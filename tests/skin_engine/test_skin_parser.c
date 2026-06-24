/**
 * @file test_skin_parser.c
 * @brief Unit tests for skin_json_parse().
 *
 * Covers: minimal valid JSON, all three widget types, optional fields,
 * multi-screen skins, schema_version validation, and all error-return codes.
 */

#include "skin_parser.h"
#include "skin_types.h"
#include "unity.h"
#include <stdint.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

/* ── Minimal valid JSON templates ────────────────────────────────────────── */

#define MINIMAL_JSON                                                           \
  "{"                                                                          \
  "  \"name\": \"TestSkin\","                                                  \
  "  \"schema_version\": 1,"                                                   \
  "  \"resolution\": [1024, 600],"                                             \
  "  \"screens\": ["                                                           \
  "    {"                                                                      \
  "      \"name\": \"main\","                                                  \
  "      \"bg_color\": \"#FF000000\","                                         \
  "      \"widgets\": []"                                                      \
  "    }"                                                                      \
  "  ]"                                                                        \
  "}"

/* ── Tests: NULL / argument validation ──────────────────────────────────── */

void test_parse_null_json_str(void) {
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_NULL_ARG, skin_json_parse(NULL, &desc));
}

void test_parse_null_out(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_NULL_ARG,
                        skin_json_parse(MINIMAL_JSON, NULL));
}

void test_parse_both_null(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_NULL_ARG, skin_json_parse(NULL, NULL));
}

/* ── Tests: malformed JSON ───────────────────────────────────────────────── */

void test_parse_empty_string(void) {
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_MALFORMED, skin_json_parse("", &desc));
}

void test_parse_not_json(void) {
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_MALFORMED,
                        skin_json_parse("not json at all", &desc));
}

void test_parse_truncated_json(void) {
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_MALFORMED,
                        skin_json_parse("{\"schema_version\":", &desc));
}

/* ── Tests: schema_version ───────────────────────────────────────────────── */

void test_parse_missing_schema_version(void) {
  skin_desc_t desc;
  const char *json = "{\"name\":\"x\",\"screens\":[{\"name\":\"s\","
                     "\"bg_color\":\"#FF000000\",\"widgets\":[]}]}";
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_VERSION, skin_json_parse(json, &desc));
}

void test_parse_schema_version_2_unsupported(void) {
  skin_desc_t desc;
  const char *json = "{\"schema_version\":2,\"screens\":["
                     "{\"name\":\"s\",\"bg_color\":\"#FF000000\","
                     "\"widgets\":[]}]}";
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_VERSION, skin_json_parse(json, &desc));
}

void test_parse_schema_version_zero(void) {
  skin_desc_t desc;
  const char *json = "{\"schema_version\":0,\"screens\":["
                     "{\"name\":\"s\",\"bg_color\":\"#FF000000\","
                     "\"widgets\":[]}]}";
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_VERSION, skin_json_parse(json, &desc));
}

void test_parse_schema_version_string_not_int(void) {
  skin_desc_t desc;
  const char *json = "{\"schema_version\":\"1\",\"screens\":["
                     "{\"name\":\"s\",\"bg_color\":\"#FF000000\","
                     "\"widgets\":[]}]}";
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_VERSION, skin_json_parse(json, &desc));
}

/* ── Tests: missing screens ──────────────────────────────────────────────── */

void test_parse_no_screens_key(void) {
  skin_desc_t desc;
  const char *json = "{\"schema_version\":1,\"name\":\"x\"}";
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_NO_SCREEN, skin_json_parse(json, &desc));
}

void test_parse_empty_screens_array(void) {
  skin_desc_t desc;
  const char *json = "{\"schema_version\":1,\"screens\":[]}";
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_NO_SCREEN, skin_json_parse(json, &desc));
}

/* ── Tests: successful minimal parse ────────────────────────────────────── */

void test_parse_minimal_valid(void) {
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(MINIMAL_JSON, &desc));
  TEST_ASSERT_EQUAL_STRING("TestSkin", desc.name);
  TEST_ASSERT_EQUAL_UINT32(1, desc.schema_version);
  TEST_ASSERT_EQUAL_UINT16(1024, desc.res_w);
  TEST_ASSERT_EQUAL_UINT16(600, desc.res_h);
  TEST_ASSERT_EQUAL_UINT8(1, desc.screen_count);
  TEST_ASSERT_EQUAL_STRING("main", desc.screens[0].name);
  TEST_ASSERT_EQUAL_UINT8(0, desc.screens[0].widget_count);
}

void test_parse_screen_bg_color(void) {
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(MINIMAL_JSON, &desc));
  TEST_ASSERT_EQUAL_UINT8(0xFF, desc.screens[0].bg_color.a);
  TEST_ASSERT_EQUAL_UINT8(0x00, desc.screens[0].bg_color.r);
  TEST_ASSERT_EQUAL_UINT8(0x00, desc.screens[0].bg_color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, desc.screens[0].bg_color.b);
}

/* ── Tests: label widget ─────────────────────────────────────────────────── */

void test_parse_label_widget(void) {
  const char *json = "{"
                     "  \"schema_version\": 1,"
                     "  \"name\": \"s\","
                     "  \"resolution\": [1024, 600],"
                     "  \"screens\": [{"
                     "    \"name\": \"main\","
                     "    \"bg_color\": \"#FF000000\","
                     "    \"widgets\": [{"
                     "      \"type\": \"label\","
                     "      \"x\": 100, \"y\": 50, \"w\": 200, \"h\": 80,"
                     "      \"opacity\": 255,"
                     "      \"font\": \"fonts/orbitron_40.bin\","
                     "      \"text_color\": \"#FFFF4500\","
                     "      \"align\": \"center\","
                     "      \"binding\": \"powertrain.rpm\","
                     "      \"format\": \"uint16\","
                     "      \"static_text\": \"0000\""
                     "    }]"
                     "  }]"
                     "}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(1, desc.screens[0].widget_count);

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_LABEL, w->type);
  TEST_ASSERT_EQUAL_INT16(100, w->x);
  TEST_ASSERT_EQUAL_INT16(50, w->y);
  TEST_ASSERT_EQUAL_INT16(200, w->w);
  TEST_ASSERT_EQUAL_INT16(80, w->h);
  TEST_ASSERT_EQUAL_UINT8(255, w->opacity);
  TEST_ASSERT_EQUAL_STRING("fonts/orbitron_40.bin", w->label.font_id);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->label.text_color.a);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->label.text_color.r);
  TEST_ASSERT_EQUAL_UINT8(0x45, w->label.text_color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->label.text_color.b);
  TEST_ASSERT_EQUAL_INT(SKIN_ALIGN_CENTER, w->label.align);
  TEST_ASSERT_EQUAL_STRING("powertrain.rpm", w->label.binding);
  TEST_ASSERT_EQUAL_STRING("uint16", w->label.format);
  TEST_ASSERT_EQUAL_STRING("0000", w->label.static_text);
}

void test_parse_label_align_right(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"label\",\"x\":0,\"y\":0,\"w\":10,\"h\":10,"
      "\"align\":\"right\"}]}]}";
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_INT(SKIN_ALIGN_RIGHT,
                        desc.screens[0].widgets[0].label.align);
}

void test_parse_label_align_left_default(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"label\",\"x\":0,\"y\":0,\"w\":10,\"h\":10}]}]}";
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_INT(SKIN_ALIGN_LEFT,
                        desc.screens[0].widgets[0].label.align);
}

void test_parse_label_default_static_text(void) {
  /* When static_text is absent, the parser should default to "---" */
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"label\",\"x\":0,\"y\":0,\"w\":10,\"h\":10}]}]}";
  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_STRING("---", desc.screens[0].widgets[0].label.static_text);
}

/* ── Tests: rect widget ──────────────────────────────────────────────────── */

void test_parse_rect_widget(void) {
  const char *json = "{"
                     "  \"schema_version\": 1,"
                     "  \"name\": \"s\","
                     "  \"resolution\": [1024, 600],"
                     "  \"screens\": [{"
                     "    \"name\": \"main\","
                     "    \"bg_color\": \"#FF000000\","
                     "    \"widgets\": [{"
                     "      \"type\": \"rect\","
                     "      \"x\": 0, \"y\": 0, \"w\": 1024, \"h\": 10,"
                     "      \"bg_color\": \"#FFAE0000\","
                     "      \"border_color\": \"#FF000000\","
                     "      \"border_width\": 2,"
                     "      \"radius\": 4"
                     "    }]"
                     "  }]"
                     "}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_RECT, w->type);
  TEST_ASSERT_EQUAL_INT16(0, w->x);
  TEST_ASSERT_EQUAL_INT16(0, w->y);
  TEST_ASSERT_EQUAL_INT16(1024, w->w);
  TEST_ASSERT_EQUAL_INT16(10, w->h);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->rect.bg_color.a);
  TEST_ASSERT_EQUAL_UINT8(0xAE, w->rect.bg_color.r);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->rect.bg_color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->rect.bg_color.b);
  TEST_ASSERT_EQUAL_UINT8(2, w->rect.border_width);
  TEST_ASSERT_EQUAL_UINT8(4, w->rect.border_radius);
}

/* ── Tests: image widget ─────────────────────────────────────────────────── */

void test_parse_image_widget(void) {
  const char *json = "{"
                     "  \"schema_version\": 1,"
                     "  \"name\": \"s\","
                     "  \"resolution\": [1024, 600],"
                     "  \"screens\": [{"
                     "    \"name\": \"main\","
                     "    \"bg_color\": \"#FF000000\","
                     "    \"widgets\": [{"
                     "      \"type\": \"image\","
                     "      \"x\": 0, \"y\": 0, \"w\": 1024, \"h\": 600,"
                     "      \"src\": \"images/race_bg.bin\""
                     "    }]"
                     "  }]"
                     "}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_IMAGE, w->type);
  TEST_ASSERT_EQUAL_INT16(1024, w->w);
  TEST_ASSERT_EQUAL_INT16(600, w->h);
  TEST_ASSERT_EQUAL_STRING("images/race_bg.bin", w->image.src);
}

/* ── Tests: multiple widgets ─────────────────────────────────────────────── */

void test_parse_multiple_widgets(void) {
  const char *json =
      "{"
      "  \"schema_version\": 1,"
      "  \"name\": \"s\","
      "  \"resolution\": [1024, 600],"
      "  \"screens\": [{"
      "    \"name\": \"main\","
      "    \"bg_color\": \"#FF000000\","
      "    \"widgets\": ["
      "      {\"type\":\"rect\",\"x\":0,\"y\":0,\"w\":10,\"h\":10},"
      "      {\"type\":\"label\",\"x\":0,\"y\":0,\"w\":10,\"h\":10},"
      "      {\"type\":\"image\",\"x\":0,\"y\":0,\"w\":10,\"h\":10,"
      "       \"src\":\"img.bin\"}"
      "    ]"
      "  }]"
      "}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(3, desc.screens[0].widget_count);
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_RECT, desc.screens[0].widgets[0].type);
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_LABEL,
                        desc.screens[0].widgets[1].type);
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_IMAGE,
                        desc.screens[0].widgets[2].type);
}

/* ── Tests: multiple screens ─────────────────────────────────────────────── */

void test_parse_two_screens(void) {
  const char *json =
      "{"
      "  \"schema_version\": 1,"
      "  \"name\": \"s\","
      "  \"resolution\": [1024, 600],"
      "  \"screens\": ["
      "    {\"name\":\"race\",   \"bg_color\":\"#FF000000\",\"widgets\":[]},"
      "    {\"name\":\"qualify\",\"bg_color\":\"#FF222222\",\"widgets\":[]}"
      "  ]"
      "}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(2, desc.screen_count);
  TEST_ASSERT_EQUAL_STRING("race", desc.screens[0].name);
  TEST_ASSERT_EQUAL_STRING("qualify", desc.screens[1].name);
}

/* ── Tests: widget count clamping ────────────────────────────────────────── */

void test_parse_widget_count_clamped_to_max(void) {
  /* Build a JSON with SKIN_MAX_WIDGETS_DESC + 5 widgets */
  char json[16384];
  int pos = 0;
  pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                  "{\"schema_version\":1,\"name\":\"s\","
                  "\"resolution\":[1024,600],"
                  "\"screens\":[{\"name\":\"m\","
                  "\"bg_color\":\"#FF000000\",\"widgets\":[");

  int n = SKIN_MAX_WIDGETS_DESC + 5;
  for (int i = 0; i < n && pos < (int)sizeof(json) - 100; i++) {
    if (i > 0)
      pos += snprintf(json + pos, sizeof(json) - (size_t)pos, ",");
    pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                    "{\"type\":\"rect\",\"x\":0,\"y\":0,\"w\":1,\"h\":1}");
  }
  snprintf(json + pos, sizeof(json) - (size_t)pos, "]}]}");

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(SKIN_MAX_WIDGETS_DESC, desc.screens[0].widget_count);
}

/* ── Tests: optional field absence ──────────────────────────────────────── */

void test_parse_widget_missing_optional_fields_defaults(void) {
  /* Minimal widget with only type; geometry defaults to 0 */
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"rect\"}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT16(0, w->x);
  TEST_ASSERT_EQUAL_INT16(0, w->y);
  TEST_ASSERT_EQUAL_INT16(0, w->w);
  TEST_ASSERT_EQUAL_INT16(0, w->h);
  TEST_ASSERT_EQUAL_UINT8(255, w->opacity); /* default is fully opaque */
}

/* ── Tests: bar widget ───────────────────────────────────────────────────── */

void test_parse_bar_widget_with_thresholds(void) {
  const char *json =
      "{"
      "  \"schema_version\": 1,"
      "  \"name\": \"s\","
      "  \"resolution\": [1024, 600],"
      "  \"screens\": [{"
      "    \"name\": \"main\","
      "    \"bg_color\": \"#FF000000\","
      "    \"widgets\": [{"
      "      \"type\": \"bar\","
      "      \"x\": 112, \"y\": 560, \"w\": 800, \"h\": 20,"
      "      \"binding\": \"powertrain.throttle_pct\","
      "      \"min_val\": 0,"
      "      \"max_val\": 100,"
      "      \"direction\": 0,"
      "      \"bg_color\": \"#FF222222\","
      "      \"thresholds\": ["
      "        { \"value\": 0,  \"color\": \"#FF00FF00\" },"
      "        { \"value\": 70, \"color\": \"#FFFF8800\" },"
      "        { \"value\": 90, \"color\": \"#FFFF0000\" }"
      "      ]"
      "    }]"
      "  }]"
      "}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_BAR, w->type);
  TEST_ASSERT_EQUAL_INT16(112, w->x);
  TEST_ASSERT_EQUAL_INT16(560, w->y);
  TEST_ASSERT_EQUAL_INT16(800, w->w);
  TEST_ASSERT_EQUAL_INT16(20, w->h);
  TEST_ASSERT_EQUAL_STRING("powertrain.throttle_pct", w->bar.binding);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->bar.min_val);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, w->bar.max_val);
  TEST_ASSERT_EQUAL_UINT8(0, w->bar.direction);

  TEST_ASSERT_EQUAL_UINT8(0x22, w->bar.bg_color.r);
  TEST_ASSERT_EQUAL_UINT8(0x22, w->bar.bg_color.g);
  TEST_ASSERT_EQUAL_UINT8(0x22, w->bar.bg_color.b);

  TEST_ASSERT_EQUAL_UINT8(3, w->bar.threshold_count);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->bar.thresholds[0].value);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->bar.thresholds[0].color.r);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->bar.thresholds[0].color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->bar.thresholds[0].color.b);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 70.0f, w->bar.thresholds[1].value);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->bar.thresholds[1].color.r);
  TEST_ASSERT_EQUAL_UINT8(0x88, w->bar.thresholds[1].color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->bar.thresholds[1].color.b);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 90.0f, w->bar.thresholds[2].value);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->bar.thresholds[2].color.r);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->bar.thresholds[2].color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->bar.thresholds[2].color.b);
}

void test_parse_bar_no_thresholds(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"bar\",\"x\":0,\"y\":0,\"w\":100,\"h\":10,"
      "\"min_val\":0,\"max_val\":8500}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_BAR, w->type);
  TEST_ASSERT_EQUAL_UINT8(0, w->bar.threshold_count);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 8500.0f, w->bar.max_val);
}

void test_parse_bar_defaults(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"bar\",\"x\":0,\"y\":0,\"w\":100,\"h\":10}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_BAR, w->type);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->bar.min_val);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, w->bar.max_val);
  TEST_ASSERT_EQUAL_UINT8(0, w->bar.direction);
  TEST_ASSERT_EQUAL_UINT8(0, w->bar.threshold_count);
  TEST_ASSERT_EQUAL_STRING("", w->bar.binding);
}

void test_parse_bar_vertical_direction(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"bar\",\"x\":0,\"y\":0,\"w\":20,\"h\":200,"
      "\"direction\":1}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(1, desc.screens[0].widgets[0].bar.direction);
}

void test_parse_bar_thresholds_clamped_to_8(void) {
  char json[4096];
  int pos = 0;
  pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                  "{\"schema_version\":1,\"name\":\"s\","
                  "\"resolution\":[1024,600],"
                  "\"screens\":[{\"name\":\"m\","
                  "\"bg_color\":\"#FF000000\",\"widgets\":[{"
                  "\"type\":\"bar\",\"x\":0,\"y\":0,\"w\":10,\"h\":10,"
                  "\"thresholds\":[");
  for (int i = 0; i < 12; i++) {
    if (i > 0)
      pos += snprintf(json + pos, sizeof(json) - (size_t)pos, ",");
    pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                    "{\"value\":%d,\"color\":\"#FFFFFFFF\"}", i * 100);
  }
  snprintf(json + pos, sizeof(json) - (size_t)pos, "]}]}]}");

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(8, desc.screens[0].widgets[0].bar.threshold_count);
}

void test_parse_indicator_threshold_mode(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"indicator\",\"x\":10,\"y\":20,\"w\":30,\"h\":30,"
      "\"binding\":\"powertrain.gear\",\"bit_mask\":0,\"threshold_on\":1,"
      "\"color_on\":\"#FF00FF00\",\"color_off\":\"#FFFF0000\","
      "\"blink_when_on\":1}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_INDICATOR, w->type);
  TEST_ASSERT_EQUAL_INT16(10, w->x);
  TEST_ASSERT_EQUAL_INT16(20, w->y);
  TEST_ASSERT_EQUAL_INT16(30, w->w);
  TEST_ASSERT_EQUAL_INT16(30, w->h);
  TEST_ASSERT_EQUAL_STRING("powertrain.gear", w->indicator.binding);
  TEST_ASSERT_EQUAL_UINT8(0, w->indicator.bit_mask);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, w->indicator.threshold_on);
  /* #FF00FF00 → r=0x00, g=0xFF, b=0x00 */
  TEST_ASSERT_EQUAL_UINT8(0x00, w->indicator.color_on.r);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->indicator.color_on.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->indicator.color_on.b);
  /* #FFFF0000 → r=0xFF, g=0x00, b=0x00 */
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->indicator.color_off.r);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->indicator.color_off.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->indicator.color_off.b);
}

void test_parse_indicator_bitmask_mode(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"indicator\",\"x\":0,\"y\":0,\"w\":20,\"h\":20,"
      "\"binding\":\"electronics.flags\",\"bit_mask\":4,\"threshold_on\":99,"
      "\"color_on\":\"#FF00FF00\",\"color_off\":\"#FF333333\"}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_INDICATOR, w->type);
  TEST_ASSERT_EQUAL_STRING("electronics.flags", w->indicator.binding);
  TEST_ASSERT_EQUAL_UINT8(4, w->indicator.bit_mask);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->indicator.threshold_on);
}

void test_parse_indicator_defaults(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"indicator\",\"x\":0,\"y\":0,\"w\":10,\"h\":10}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_INDICATOR, w->type);
  TEST_ASSERT_EQUAL_STRING("", w->indicator.binding);
  TEST_ASSERT_EQUAL_UINT8(0, w->indicator.bit_mask);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->indicator.threshold_on);
}

/* ── Tests: led_strip widget ─────────────────────────────────────────── */

void test_parse_led_strip_full(void) {
  const char *json =
      "{"
      "  \"schema_version\": 1,"
      "  \"name\": \"s\","
      "  \"resolution\": [1024, 600],"
      "  \"screens\": [{"
      "    \"name\": \"main\","
      "    \"bg_color\": \"#FF000000\","
      "    \"widgets\": [{"
      "      \"type\": \"led_strip\","
      "      \"x\": 50, \"y\": 10, \"w\": 900, \"h\": 30,"
      "      \"binding\": \"powertrain.rpm\","
      "      \"min_val\": 0,"
      "      \"max_val\": 8500,"
      "      \"led_count\": 15,"
      "      \"gap\": 4,"
      "      \"bg_color_off\": \"#FF222222\","
      "      \"thresholds\": ["
      "        { \"value\": 0,    \"color\": \"#FF00FF00\" },"
      "        { \"value\": 5000, \"color\": \"#FFFFFF00\" },"
      "        { \"value\": 7000, \"color\": \"#FFFF0000\" }"
      "      ],"
      "      \"blink_above\": 8000"
      "    }]"
      "  }]"
      "}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_LED_STRIP, w->type);
  TEST_ASSERT_EQUAL_INT16(50, w->x);
  TEST_ASSERT_EQUAL_INT16(10, w->y);
  TEST_ASSERT_EQUAL_INT16(900, w->w);
  TEST_ASSERT_EQUAL_INT16(30, w->h);
  TEST_ASSERT_EQUAL_STRING("powertrain.rpm", w->led_strip.binding);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->led_strip.min_val);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 8500.0f, w->led_strip.max_val);
  TEST_ASSERT_EQUAL_UINT8(15, w->led_strip.led_count);
  TEST_ASSERT_EQUAL_UINT8(4, w->led_strip.gap);

  TEST_ASSERT_EQUAL_UINT8(0x22, w->led_strip.bg_color_off.r);
  TEST_ASSERT_EQUAL_UINT8(0x22, w->led_strip.bg_color_off.g);
  TEST_ASSERT_EQUAL_UINT8(0x22, w->led_strip.bg_color_off.b);

  TEST_ASSERT_EQUAL_UINT8(3, w->led_strip.threshold_count);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->led_strip.thresholds[0].value);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.thresholds[0].color.r);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.thresholds[0].color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.thresholds[0].color.b);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 5000.0f, w->led_strip.thresholds[1].value);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.thresholds[1].color.r);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.thresholds[1].color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.thresholds[1].color.b);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 7000.0f, w->led_strip.thresholds[2].value);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.thresholds[2].color.r);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.thresholds[2].color.g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.thresholds[2].color.b);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 8000.0f, w->led_strip.blink_above);
}

void test_parse_led_strip_defaults(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"led_strip\",\"x\":0,\"y\":0,\"w\":100,\"h\":10}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_LED_STRIP, w->type);
  TEST_ASSERT_EQUAL_STRING("", w->led_strip.binding);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, w->led_strip.min_val);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, w->led_strip.max_val);
  TEST_ASSERT_EQUAL_UINT8(0, w->led_strip.led_count);
  TEST_ASSERT_EQUAL_UINT8(0, w->led_strip.gap);
  TEST_ASSERT_EQUAL_UINT8(0, w->led_strip.threshold_count);
  /* blink_above defaults to max_val when absent */
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, w->led_strip.blink_above);
}

void test_parse_led_strip_no_thresholds(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"led_strip\",\"x\":0,\"y\":0,\"w\":100,\"h\":10,"
      "\"min_val\":0,\"max_val\":8500,\"led_count\":10}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));

  const skin_widget_desc_t *w = &desc.screens[0].widgets[0];
  TEST_ASSERT_EQUAL_INT(SKIN_WIDGET_TYPE_LED_STRIP, w->type);
  TEST_ASSERT_EQUAL_UINT8(0, w->led_strip.threshold_count);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 8500.0f, w->led_strip.max_val);
  TEST_ASSERT_EQUAL_UINT8(10, w->led_strip.led_count);
}

void test_parse_led_strip_thresholds_clamped_to_8(void) {
  char json[4096];
  int pos = 0;
  pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                  "{\"schema_version\":1,\"name\":\"s\","
                  "\"resolution\":[1024,600],"
                  "\"screens\":[{\"name\":\"m\","
                  "\"bg_color\":\"#FF000000\",\"widgets\":[{"
                  "\"type\":\"led_strip\",\"x\":0,\"y\":0,\"w\":10,\"h\":10,"
                  "\"thresholds\":[");
  for (int i = 0; i < 12; i++) {
    if (i > 0)
      pos += snprintf(json + pos, sizeof(json) - (size_t)pos, ",");
    pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                    "{\"value\":%d,\"color\":\"#FFFFFFFF\"}", i * 1000);
  }
  snprintf(json + pos, sizeof(json) - (size_t)pos, "]}]}]}");

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(8, desc.screens[0].widgets[0].led_strip.threshold_count);
}

void test_parse_led_strip_led_count_clamped_to_20(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"led_strip\",\"x\":0,\"y\":0,\"w\":100,\"h\":10,"
      "\"led_count\":200}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_EQUAL_UINT8(20, desc.screens[0].widgets[0].led_strip.led_count);
}

void test_parse_led_strip_blink_above_defaults_to_max_val(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
      "\"widgets\":[{\"type\":\"led_strip\",\"x\":0,\"y\":0,\"w\":100,\"h\":10,"
      "\"max_val\":9000}]}]}";

  skin_desc_t desc;
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, skin_json_parse(json, &desc));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 9000.0f,
                           desc.screens[0].widgets[0].led_strip.blink_above);
}

/* ── Main ───────────────────────────────────────────────────────────────── */

int main(void) {
  UNITY_BEGIN();

  /* NULL / argument errors */
  RUN_TEST(test_parse_null_json_str);
  RUN_TEST(test_parse_null_out);
  RUN_TEST(test_parse_both_null);

  /* Malformed JSON */
  RUN_TEST(test_parse_empty_string);
  RUN_TEST(test_parse_not_json);
  RUN_TEST(test_parse_truncated_json);

  /* schema_version */
  RUN_TEST(test_parse_missing_schema_version);
  RUN_TEST(test_parse_schema_version_2_unsupported);
  RUN_TEST(test_parse_schema_version_zero);
  RUN_TEST(test_parse_schema_version_string_not_int);

  /* Missing screens */
  RUN_TEST(test_parse_no_screens_key);
  RUN_TEST(test_parse_empty_screens_array);

  /* Successful parses */
  RUN_TEST(test_parse_minimal_valid);
  RUN_TEST(test_parse_screen_bg_color);

  /* Label */
  RUN_TEST(test_parse_label_widget);
  RUN_TEST(test_parse_label_align_right);
  RUN_TEST(test_parse_label_align_left_default);
  RUN_TEST(test_parse_label_default_static_text);

  /* Rect */
  RUN_TEST(test_parse_rect_widget);

  /* Image */
  RUN_TEST(test_parse_image_widget);

  /* Multiple widgets / screens */
  RUN_TEST(test_parse_multiple_widgets);
  RUN_TEST(test_parse_two_screens);
  RUN_TEST(test_parse_widget_count_clamped_to_max);
  RUN_TEST(test_parse_widget_missing_optional_fields_defaults);

  /* Bar */
  RUN_TEST(test_parse_bar_widget_with_thresholds);
  RUN_TEST(test_parse_bar_no_thresholds);
  RUN_TEST(test_parse_bar_defaults);
  RUN_TEST(test_parse_bar_vertical_direction);
  RUN_TEST(test_parse_bar_thresholds_clamped_to_8);

  /* Indicator */
  RUN_TEST(test_parse_indicator_threshold_mode);
  RUN_TEST(test_parse_indicator_bitmask_mode);
  RUN_TEST(test_parse_indicator_defaults);

  /* LED strip */
  RUN_TEST(test_parse_led_strip_full);
  RUN_TEST(test_parse_led_strip_defaults);
  RUN_TEST(test_parse_led_strip_no_thresholds);
  RUN_TEST(test_parse_led_strip_thresholds_clamped_to_8);
  RUN_TEST(test_parse_led_strip_led_count_clamped_to_20);
  RUN_TEST(test_parse_led_strip_blink_above_defaults_to_max_val);

  return UNITY_END();
}