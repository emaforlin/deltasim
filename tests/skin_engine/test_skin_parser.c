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

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 8000.0f, w->led_strip.blink.blink_above);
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
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, w->led_strip.blink.blink_above);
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
                           desc.screens[0].widgets[0].led_strip.blink.blink_above);
}

/* ── Tests: led_strip fill_mode, leds, blink_color and validation (#93) ── */

/* One screen holding one led_strip with @p fields appended after its
 * geometry. skin_desc_t is large, so it lives in static storage. */
static skin_desc_t strip_desc;

static int parse_strip(const char *fields) {
  char json[2048];
  snprintf(json, sizeof(json),
           "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
           "\"screens\":[{\"name\":\"m\",\"bg_color\":\"#FF000000\","
           "\"widgets\":[{\"type\":\"led_strip\",\"x\":0,\"y\":0,\"w\":400,"
           "\"h\":20%s%s}]}]}",
           fields[0] ? "," : "", fields);
  return skin_json_parse(json, &strip_desc);
}

static const skin_widget_desc_t *strip_widget(void) {
  return &strip_desc.screens[0].widgets[0];
}

void test_parse_led_strip_fill_mode_defaults_to_outside_in(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"min_val\":1000,\"max_val\":8000,"
                                    "\"led_count\":8"));
  TEST_ASSERT_EQUAL_INT(LED_STRIP_FILL_OUTSIDE_IN,
                        strip_widget()->led_strip.fill_mode);
}

void test_parse_led_strip_fill_mode_outside_in(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,"
                                    "\"fill_mode\":\"outside_in\""));
  TEST_ASSERT_EQUAL_INT(LED_STRIP_FILL_OUTSIDE_IN,
                        strip_widget()->led_strip.fill_mode);
}

void test_parse_led_strip_fill_mode_left_to_right(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,"
                                    "\"fill_mode\":\"left_to_right\""));
  TEST_ASSERT_EQUAL_INT(LED_STRIP_FILL_LEFT_TO_RIGHT,
                        strip_widget()->led_strip.fill_mode);
}

void test_parse_led_strip_leds_and_blink_color(void) {
  TEST_ASSERT_EQUAL_INT(
      SKIN_PARSE_OK,
      parse_strip("\"led_count\":4,"
                  "\"leds\":[\"#FFFF0000\",\"#FF00FF00\",\"#FF0000FF\","
                  "\"#FFFFFFFF\"],"
                  "\"blink\":{\"blink_color\":\"#FF112233\"}"));

  const skin_widget_desc_t *w = strip_widget();
  TEST_ASSERT_EQUAL_UINT8(4, w->led_strip.leds_count);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[0].r);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.leds[0].g);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[1].g);
  TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.leds[1].r);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[2].b);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[3].r);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[3].g);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[3].b);

  TEST_ASSERT_TRUE(w->led_strip.blink.has_color);
  TEST_ASSERT_EQUAL_UINT8(0x11, w->led_strip.blink.color.r);
  TEST_ASSERT_EQUAL_UINT8(0x22, w->led_strip.blink.color.g);
  TEST_ASSERT_EQUAL_UINT8(0x33, w->led_strip.blink.color.b);
}

void test_parse_led_strip_without_leds_or_blink_color(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, parse_strip("\"led_count\":8"));

  TEST_ASSERT_EQUAL_UINT8(0, strip_widget()->led_strip.leds_count);
  TEST_ASSERT_FALSE(strip_widget()->led_strip.blink.has_color);
}

/* blink_color is optional: without it the lit LEDs blink in their own colour.
 * Claiming a colour here would make them blink black, the zeroed default. */
void test_parse_led_strip_blink_without_color_keeps_own_color(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,"
                                    "\"blink\":{\"blink_above\":50}"));
  TEST_ASSERT_FALSE(strip_widget()->led_strip.blink.has_color);
}

/* ── blink object: timing, range, false, legacy key ─────────────────────── */

void test_parse_led_strip_blink_defaults(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"blink\":{}"));
  const skin_widget_desc_t *w = strip_widget();
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, w->led_strip.blink.blink_above);
  TEST_ASSERT_EQUAL_UINT16(LED_STRIP_BLINK_ON_MS_DEFAULT,
                           w->led_strip.blink.on_ms);
  TEST_ASSERT_EQUAL_UINT16(LED_STRIP_BLINK_OFF_MS_DEFAULT,
                           w->led_strip.blink.off_ms);
  TEST_ASSERT_EQUAL_UINT16(200, w->led_strip.blink.on_ms);
  TEST_ASSERT_EQUAL_UINT16(225, w->led_strip.blink.off_ms);
}

void test_parse_led_strip_no_blink_key_blinks_at_max_val(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"max_val\":9000"));
  const skin_widget_desc_t *w = strip_widget();
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 9000.0f, w->led_strip.blink.blink_above);
  TEST_ASSERT_EQUAL_UINT16(200, w->led_strip.blink.on_ms);
  TEST_ASSERT_EQUAL_UINT16(225, w->led_strip.blink.off_ms);
}

void test_parse_led_strip_blink_times_at_the_bounds(void) {
  TEST_ASSERT_EQUAL_INT(
      SKIN_PARSE_OK,
      parse_strip("\"led_count\":8,"
                  "\"blink\":{\"on_time\":50,\"off_time\":5000}"));
  TEST_ASSERT_EQUAL_UINT16(50, strip_widget()->led_strip.blink.on_ms);
  TEST_ASSERT_EQUAL_UINT16(5000, strip_widget()->led_strip.blink.off_ms);
}

/* One time given: the other keeps its default. */
void test_parse_led_strip_blink_times_default_independently(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,"
                                    "\"blink\":{\"on_time\":100}"));
  TEST_ASSERT_EQUAL_UINT16(100, strip_widget()->led_strip.blink.on_ms);
  TEST_ASSERT_EQUAL_UINT16(225, strip_widget()->led_strip.blink.off_ms);
}

void test_parse_led_strip_rejects_blink_times_out_of_range(void) {
  static const char *bad[] = {"0", "49", "5001", "-1", "\"x\""};
  static const char *keys[] = {"on_time", "off_time"};
  char fields[128];
  for (size_t k = 0; k < 2; k++) {
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
      snprintf(fields, sizeof(fields), "\"led_count\":8,\"blink\":{\"%s\":%s}",
               keys[k], bad[i]);
      TEST_ASSERT_EQUAL_INT_MESSAGE(SKIN_PARSE_ERR_INVALID_WIDGET,
                                    parse_strip(fields), fields);
    }
  }
}

void test_parse_led_strip_rejects_blink_above_out_of_range(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,\"min_val\":1000,"
                                    "\"max_val\":8000,"
                                    "\"blink\":{\"blink_above\":999}"));
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,\"min_val\":1000,"
                                    "\"max_val\":8000,"
                                    "\"blink\":{\"blink_above\":8001}"));
}

void test_parse_led_strip_blink_false_never_blinks(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"blink\":false"));
  TEST_ASSERT_EQUAL_UINT16(0, strip_widget()->led_strip.blink.on_ms);
}

void test_parse_led_strip_rejects_blink_of_another_type(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,\"blink\":\"x\""));
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,\"blink\":true"));
}

/* The pre-#93 key keeps its meaning, unchecked: above max_val, never blinks. */
void test_parse_led_strip_legacy_blink_above_above_max_val(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"max_val\":8000,"
                                    "\"blink_above\":9000"));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 9000.0f,
                           strip_widget()->led_strip.blink.blink_above);
}

/* Before the blink object, a blink_above of 0 or less turned the blink off
 * (the builder only armed it above 0). Old skins keep that meaning. */
void test_parse_led_strip_legacy_blink_above_zero_or_less_never_blinks(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"blink_above\":0"));
  TEST_ASSERT_EQUAL_UINT16(0, strip_widget()->led_strip.blink.on_ms);

  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"blink_above\":-5"));
  TEST_ASSERT_EQUAL_UINT16(0, strip_widget()->led_strip.blink.on_ms);
}

void test_parse_led_strip_legacy_positive_blink_above_keeps_timing(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"max_val\":8000,"
                                    "\"blink_above\":7500"));
  const skin_widget_desc_t *w = strip_widget();
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 7500.0f, w->led_strip.blink.blink_above);
  TEST_ASSERT_EQUAL_UINT16(200, w->led_strip.blink.on_ms);
  TEST_ASSERT_EQUAL_UINT16(225, w->led_strip.blink.off_ms);
}

void test_parse_led_strip_rejects_non_numeric_blink_above(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,"
                                    "\"blink\":{\"blink_above\":\"7500\"}"));
}

void test_parse_led_strip_blink_object_wins_over_legacy_key(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,\"max_val\":8000,"
                                    "\"blink_above\":9000,"
                                    "\"blink\":{\"blink_above\":7000}"));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 7000.0f,
                           strip_widget()->led_strip.blink.blink_above);
}

/* blink_color belongs inside "blink"; at the top level it is ignored. */
void test_parse_led_strip_top_level_blink_color_is_ignored(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"led_count\":8,"
                                    "\"blink_color\":\"#FF112233\""));
  TEST_ASSERT_FALSE(strip_widget()->led_strip.blink.has_color);
}

void test_parse_led_strip_short_leds_repeats_last_color(void) {
  TEST_ASSERT_EQUAL_INT(
      SKIN_PARSE_OK,
      parse_strip("\"led_count\":5,"
                  "\"leds\":[\"#FFFF0000\",\"#FF00FF00\"]"));

  const skin_widget_desc_t *w = strip_widget();
  TEST_ASSERT_EQUAL_UINT8(5, w->led_strip.leds_count);
  TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[0].r);
  for (int i = 1; i < 5; i++) {
    TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.leds[i].r);
    TEST_ASSERT_EQUAL_UINT8(0xFF, w->led_strip.leds[i].g);
    TEST_ASSERT_EQUAL_UINT8(0x00, w->led_strip.leds[i].b);
  }
}

/* A colour the skin cannot show is an authoring error in the new keys; the
 * old keys keep today's silent fallback, so skins that load today still do. */
void test_parse_led_strip_bad_threshold_color_keeps_fallback(void) {
  TEST_ASSERT_EQUAL_INT(
      SKIN_PARSE_OK,
      parse_strip("\"led_count\":8,\"bg_color_off\":\"nope\","
                  "\"thresholds\":[{\"value\":0,\"color\":\"nope\"}]"));
  TEST_ASSERT_EQUAL_UINT8(1, strip_widget()->led_strip.threshold_count);
}

void test_parse_led_strip_led_count_21_clamped_to_20(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK, parse_strip("\"led_count\":21"));
  TEST_ASSERT_EQUAL_UINT8(20, strip_widget()->led_strip.led_count);
  TEST_ASSERT_EQUAL_UINT8(LED_STRIP_MAX_LEDS,
                          strip_widget()->led_strip.led_count);
}

void test_parse_led_strip_absent_led_count_is_zero(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_OK,
                        parse_strip("\"min_val\":1000,\"max_val\":8000"));
  TEST_ASSERT_EQUAL_UINT8(0, strip_widget()->led_strip.led_count);
}

void test_parse_led_strip_rejects_unknown_fill_mode(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,"
                                    "\"fill_mode\":\"zigzag\""));
}

void test_parse_led_strip_rejects_bad_leds_color(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":2,"
                                    "\"leds\":[\"#FFFF0000\",\"nope\"]"));
}

void test_parse_led_strip_rejects_bad_blink_color(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,"
                                    "\"blink\":{\"blink_color\":\"nope\"}"));
}

void test_parse_led_strip_rejects_min_equal_to_max(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,"
                                    "\"min_val\":8000,\"max_val\":8000"));
}

void test_parse_led_strip_rejects_min_above_max(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":8,"
                                    "\"min_val\":9000,\"max_val\":8000"));
}

void test_parse_led_strip_rejects_explicit_zero_led_count(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":0"));
}

void test_parse_led_strip_rejects_negative_led_count(void) {
  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        parse_strip("\"led_count\":-1"));
}

/* One bad strip fails the whole skin, wherever it sits. */
void test_parse_invalid_widget_on_a_later_screen_fails_the_skin(void) {
  const char *json =
      "{\"schema_version\":1,\"name\":\"s\",\"resolution\":[1024,600],"
      "\"screens\":["
      "{\"name\":\"ok\",\"widgets\":[{\"type\":\"rect\",\"x\":0,\"y\":0,"
      "\"w\":10,\"h\":10}]},"
      "{\"name\":\"bad\",\"widgets\":[{\"type\":\"rect\",\"x\":0,\"y\":0,"
      "\"w\":10,\"h\":10},{\"type\":\"led_strip\",\"x\":0,\"y\":0,\"w\":10,"
      "\"h\":10,\"led_count\":4,\"fill_mode\":\"zigzag\"}]}]}";

  TEST_ASSERT_EQUAL_INT(SKIN_PARSE_ERR_INVALID_WIDGET,
                        skin_json_parse(json, &strip_desc));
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

  /* LED strip: fill_mode, leds, blink_color, validation */
  RUN_TEST(test_parse_led_strip_fill_mode_defaults_to_outside_in);
  RUN_TEST(test_parse_led_strip_fill_mode_outside_in);
  RUN_TEST(test_parse_led_strip_fill_mode_left_to_right);
  RUN_TEST(test_parse_led_strip_leds_and_blink_color);
  RUN_TEST(test_parse_led_strip_without_leds_or_blink_color);
  RUN_TEST(test_parse_led_strip_blink_without_color_keeps_own_color);
  RUN_TEST(test_parse_led_strip_blink_defaults);
  RUN_TEST(test_parse_led_strip_no_blink_key_blinks_at_max_val);
  RUN_TEST(test_parse_led_strip_blink_times_at_the_bounds);
  RUN_TEST(test_parse_led_strip_blink_times_default_independently);
  RUN_TEST(test_parse_led_strip_rejects_blink_times_out_of_range);
  RUN_TEST(test_parse_led_strip_rejects_blink_above_out_of_range);
  RUN_TEST(test_parse_led_strip_blink_false_never_blinks);
  RUN_TEST(test_parse_led_strip_rejects_blink_of_another_type);
  RUN_TEST(test_parse_led_strip_legacy_blink_above_above_max_val);
  RUN_TEST(test_parse_led_strip_legacy_blink_above_zero_or_less_never_blinks);
  RUN_TEST(test_parse_led_strip_legacy_positive_blink_above_keeps_timing);
  RUN_TEST(test_parse_led_strip_rejects_non_numeric_blink_above);
  RUN_TEST(test_parse_led_strip_blink_object_wins_over_legacy_key);
  RUN_TEST(test_parse_led_strip_top_level_blink_color_is_ignored);
  RUN_TEST(test_parse_led_strip_short_leds_repeats_last_color);
  RUN_TEST(test_parse_led_strip_bad_threshold_color_keeps_fallback);
  RUN_TEST(test_parse_led_strip_led_count_21_clamped_to_20);
  RUN_TEST(test_parse_led_strip_absent_led_count_is_zero);
  RUN_TEST(test_parse_led_strip_rejects_unknown_fill_mode);
  RUN_TEST(test_parse_led_strip_rejects_bad_leds_color);
  RUN_TEST(test_parse_led_strip_rejects_bad_blink_color);
  RUN_TEST(test_parse_led_strip_rejects_min_equal_to_max);
  RUN_TEST(test_parse_led_strip_rejects_min_above_max);
  RUN_TEST(test_parse_led_strip_rejects_explicit_zero_led_count);
  RUN_TEST(test_parse_led_strip_rejects_negative_led_count);
  RUN_TEST(test_parse_invalid_widget_on_a_later_screen_fails_the_skin);

  return UNITY_END();
}