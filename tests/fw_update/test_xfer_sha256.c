/**
 * @file test_xfer_sha256.c
 * @brief The portable SHA-256 libs/fw_update hashes a received object with (#124):
 *        the FIPS 180-2 vectors, and updates split at odd points.
 */

#include "unity.h"
#include "xfer_sha256.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void hex(const uint8_t digest[XFER_SHA256_LEN], char out[2 * XFER_SHA256_LEN + 1]) {
	for (int i = 0; i < XFER_SHA256_LEN; i++) {
		snprintf(&out[2 * i], 3, "%02x", digest[i]);
	}
}

static void assert_digest(const char *expected, const void *data, size_t len) {
	xfer_sha256_t ctx;
	uint8_t digest[XFER_SHA256_LEN];
	char text[2 * XFER_SHA256_LEN + 1];
	xfer_sha256_init(&ctx);
	xfer_sha256_update(&ctx, data, len);
	xfer_sha256_final(&ctx, digest);
	hex(digest, text);
	TEST_ASSERT_EQUAL_STRING(expected, text);
}

void test_empty_message(void) {
	assert_digest("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", NULL, 0);
}

void test_abc(void) { assert_digest("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "abc", 3); }

void test_448_bit_message(void) {
	/* 56 bytes: the padding spills into a second block. */
	const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
	assert_digest("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", m, strlen(m));
}

void test_one_million_a(void) {
	xfer_sha256_t ctx;
	uint8_t digest[XFER_SHA256_LEN];
	char text[2 * XFER_SHA256_LEN + 1];
	static uint8_t chunk[1000];
	memset(chunk, 'a', sizeof chunk);
	xfer_sha256_init(&ctx);
	for (int i = 0; i < 1000; i++) {
		xfer_sha256_update(&ctx, chunk, sizeof chunk);
	}
	xfer_sha256_final(&ctx, digest);
	hex(digest, text);
	TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", text);
}

void test_split_updates_match_one_update(void) {
	/* The update task hashes one XFER chunk at a time, 1..60 bytes, so block
	 * boundaries fall anywhere inside an update. */
	static uint8_t data[1000];
	for (size_t i = 0; i < sizeof data; i++) {
		data[i] = (uint8_t)i;
	}
	const size_t splits[] = {1, 7, 55, 60, 63, 64, 65, 129};
	for (size_t s = 0; s < sizeof splits / sizeof splits[0]; s++) {
		xfer_sha256_t ctx;
		uint8_t digest[XFER_SHA256_LEN];
		char text[2 * XFER_SHA256_LEN + 1];
		xfer_sha256_init(&ctx);
		for (size_t off = 0; off < sizeof data; off += splits[s]) {
			size_t n = sizeof data - off < splits[s] ? sizeof data - off : splits[s];
			xfer_sha256_update(&ctx, &data[off], n);
		}
		xfer_sha256_final(&ctx, digest);
		hex(digest, text);
		TEST_ASSERT_EQUAL_STRING_MESSAGE("a8af099bf2e878609558dbf69d8f88f4a31040a8cf84b549a0cfa912f12ffc3f", text,
										 "split update digest differs");
	}
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_empty_message);
	RUN_TEST(test_abc);
	RUN_TEST(test_448_bit_message);
	RUN_TEST(test_one_million_a);
	RUN_TEST(test_split_updates_match_one_update);
	return UNITY_END();
}
