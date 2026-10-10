#include "../../include/skin_engine.h"
#include "esp_err.h"
#include "skin_engine.h"
#include "unity.h"
#include <stdio.h>

#define TEST_SKIN_DIR "../../../test_skins"

TEST_CASE("smoke test", "[skin_engine]") { TEST_ASSERT_EQUAL(2, 1 + 1); }

TEST_CASE("invalid schema version", "[skin_engine]") {
	skin_engine_t engine;
	render_engine_t render;
	skin_engine_init(&engine, &render, TEST_SKIN_DIR "/invalid_schema_version", NULL);
	esp_err_t ret = skin_engine_load(&engine);

	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, ret);
}

TEST_CASE("malformed json", "[skin_engine]") {
	skin_engine_t engine;
	render_engine_t render;
	skin_engine_init(&engine, &render, TEST_SKIN_DIR "/malformed_json", NULL);
	esp_err_t ret = skin_engine_load(&engine);

	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, ret);
}

TEST_CASE("no fonts defined (fallback)", "[font_parser]") {
	skin_engine_t engine;
	render_engine_t render;
	skin_engine_init(&engine, &render, TEST_SKIN_DIR "/missing_fonts", NULL);

	cJSON *root = NULL;
	char *buf = NULL;

	esp_err_t ret = read_json_file(engine.skin_dir, &buf);
	TEST_ASSERT_EQUAL(ESP_OK, ret);

	ret = load_font_assets(&engine, root);
	TEST_ASSERT_EQUAL(ESP_OK, ret);
}

void app_main(void) {
	printf("Running skin_engine tests...\n");
	UNITY_BEGIN();
	unity_run_all_tests();
	UNITY_END();
}