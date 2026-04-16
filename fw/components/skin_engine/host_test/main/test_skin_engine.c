#include "../../include/skin_engine.h"
#include "unity.h"
#include <stdio.h>

TEST_CASE("smoke test", "[skin_engine]") { TEST_ASSERT_EQUAL(2, 1 + 1); }

TEST_CASE("invalid schema version", "[skin_engine]") {
	skin_engine_t engine;
	render_engine_t render;
	skin_engine_init(&engine, &render,
					 "../../../test_skins/invalid_schema_version");
	esp_err_t ret = skin_engine_load(&engine);

	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, ret);
}

TEST_CASE("malformed json", "[skin_engine]") {
	skin_engine_t engine;
	render_engine_t render;
	skin_engine_init(&engine, &render, "../../../test_skins/malformed_json");
	esp_err_t ret = skin_engine_load(&engine);

	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, ret);
}

void app_main(void) {
	printf("Running skin_engine tests...\n");
	UNITY_BEGIN();
	unity_run_all_tests();
	UNITY_END();
}