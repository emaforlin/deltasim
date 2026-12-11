/**
 * @file test_license_vectors.c
 * @brief libs/license with the real verifier (mbedTLS) against deltasim-web's golden
 *        vectors (#146): every vector, the other MAC, every flipped bit, and the
 *        verifier's failure modes. Certificates go through exact-size heap copies,
 *        so under sim-test-asan an over-read fails the run.
 */

#include "license.h"
#include "license_golden_vectors.h"
#include "license_keys.h"
#include "license_mbedtls.h"
#include "unity.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t DEFAULT_MAC[LICENSE_MAC_SIZE] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01};
static const uint8_t OTHER_MAC[LICENSE_MAC_SIZE] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x02};

static license_trust_t golden_trust(void) {
	license_trust_t t = {license_golden_keys, license_golden_key_count, license_mbedtls_verify};
	return t;
}

static uint8_t *heap_copy(const uint8_t *src) {
	uint8_t *c = malloc(LICENSE_CERT_SIZE);
	TEST_ASSERT_NOT_NULL(c);
	memcpy(c, src, LICENSE_CERT_SIZE);
	return c;
}

static const license_golden_vector_t *find_vector(const char *name) {
	for (size_t i = 0; i < license_golden_vector_count; i++) {
		if (strcmp(license_golden_vectors[i].name, name) == 0) {
			return &license_golden_vectors[i];
		}
	}
	TEST_FAIL_MESSAGE("vector not found");
	return NULL;
}

void setUp(void) {}
void tearDown(void) {}

void test_there_are_at_least_eight_vectors(void) {
	TEST_ASSERT_GREATER_OR_EQUAL_UINT(8, license_golden_vector_count);
	TEST_ASSERT_GREATER_OR_EQUAL_UINT(1, license_golden_key_count);
}

void test_every_vector_gives_its_expected_result(void) {
	license_trust_t trust = golden_trust();
	for (size_t i = 0; i < license_golden_vector_count; i++) {
		const license_golden_vector_t *v = &license_golden_vectors[i];
		char msg[96];
		snprintf(msg, sizeof msg, "vector %s", v->name);
		const uint8_t *mac = v->has_fields ? v->fields.mac : DEFAULT_MAC;
		uint8_t *cert = heap_copy(v->certificate);
		license_fields_t out;
		license_result_t r = license_check(cert, LICENSE_CERT_SIZE, mac, &trust, &out);
		free(cert);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(v->expected, license_result_name(r), msg);
		if (v->has_fields) {
			TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->fields.version, out.version, msg);
			TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->fields.key_id, out.key_id, msg);
			TEST_ASSERT_EQUAL_MEMORY_MESSAGE(v->fields.mac, out.mac, LICENSE_MAC_SIZE, msg);
			TEST_ASSERT_EQUAL_MEMORY_MESSAGE(v->fields.license_id, out.license_id, LICENSE_ID_SIZE, msg);
			TEST_ASSERT_EQUAL_MEMORY_MESSAGE(v->fields.user_id, out.user_id, LICENSE_ID_SIZE, msg);
			TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->fields.issued_at, out.issued_at, msg);
		}
	}
}

void test_valid_for_another_mac_is_wrong_device(void) {
	license_trust_t trust = golden_trust();
	uint8_t *cert = heap_copy(find_vector("valid")->certificate);
	license_fields_t out;
	TEST_ASSERT_EQUAL_INT(LICENSE_WRONG_DEVICE, license_check(cert, LICENSE_CERT_SIZE, OTHER_MAC, &trust, &out));
	TEST_ASSERT_EQUAL_MEMORY(DEFAULT_MAC, out.mac, LICENSE_MAC_SIZE);
	free(cert);
}

void test_no_flipped_bit_is_valid(void) {
	license_trust_t trust = golden_trust();
	const license_golden_vector_t *valid = find_vector("valid");
	uint8_t *cert = heap_copy(valid->certificate);
	for (size_t byte = 0; byte < LICENSE_CERT_SIZE; byte++) {
		for (int bit = 0; bit < 8; bit++) {
			cert[byte] ^= (uint8_t)(1u << bit);
			license_result_t expected = byte == 0   ? LICENSE_UNKNOWN_VERSION
										: byte == 1 ? LICENSE_UNKNOWN_KEY
													: LICENSE_BAD_SIGNATURE;
			char msg[48];
			snprintf(msg, sizeof msg, "byte %u bit %d", (unsigned)byte, bit);
			license_result_t r = license_check(cert, LICENSE_CERT_SIZE, DEFAULT_MAC, &trust, NULL);
			TEST_ASSERT_EQUAL_INT_MESSAGE(expected, r, msg);
			cert[byte] ^= (uint8_t)(1u << bit);
		}
	}
	free(cert);
}

void test_verifier_failure_modes(void) {
	const license_golden_vector_t *valid = find_vector("valid");
	uint8_t zero_key[LICENSE_PUBKEY_SIZE] = {0};
	uint8_t zero_sig[LICENSE_SIGNATURE_SIZE] = {0};
	TEST_ASSERT_EQUAL_INT(LICENSE_VERIFY_FAILED,
						  license_mbedtls_verify(zero_key, valid->certificate, LICENSE_SIGNED_SIZE,
												 valid->certificate + LICENSE_SIGNED_SIZE));
	TEST_ASSERT_EQUAL_INT(LICENSE_VERIFY_BAD, license_mbedtls_verify(license_golden_keys[0].public_key,
																	 valid->certificate, LICENSE_SIGNED_SIZE, zero_sig));
	TEST_ASSERT_EQUAL_INT(LICENSE_VERIFY_OK,
						  license_mbedtls_verify(license_golden_keys[0].public_key, valid->certificate,
												 LICENSE_SIGNED_SIZE, valid->certificate + LICENSE_SIGNED_SIZE));

	license_key_t bad_key;
	bad_key.key_id = 0;
	memset(bad_key.public_key, 0, sizeof bad_key.public_key);
	license_trust_t trust = {&bad_key, 1, license_mbedtls_verify};
	uint8_t *cert = heap_copy(valid->certificate);
	TEST_ASSERT_EQUAL_INT(LICENSE_VERIFY_ERROR, license_check(cert, LICENSE_CERT_SIZE, DEFAULT_MAC, &trust, NULL));
	free(cert);
}

void test_compiled_in_keys_are_the_golden_test_key(void) {
	size_t count = 99;
	const license_key_t *keys = license_trusted_keys(&count);
	TEST_ASSERT_EQUAL_UINT(1, count);
	TEST_ASSERT_NOT_NULL(keys);
	TEST_ASSERT_EQUAL_UINT8(0, keys[0].key_id);
	TEST_ASSERT_EQUAL_UINT8(license_golden_keys[0].key_id, keys[0].key_id);
	TEST_ASSERT_EQUAL_MEMORY(license_golden_keys[0].public_key, keys[0].public_key, LICENSE_PUBKEY_SIZE);

	license_trust_t trust = {keys, count, license_mbedtls_verify};
	uint8_t *cert = heap_copy(find_vector("valid")->certificate);
	TEST_ASSERT_EQUAL_INT(LICENSE_VALID, license_check(cert, LICENSE_CERT_SIZE, DEFAULT_MAC, &trust, NULL));
	free(cert);
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_there_are_at_least_eight_vectors);
	RUN_TEST(test_every_vector_gives_its_expected_result);
	RUN_TEST(test_valid_for_another_mac_is_wrong_device);
	RUN_TEST(test_no_flipped_bit_is_valid);
	RUN_TEST(test_verifier_failure_modes);
	RUN_TEST(test_compiled_in_keys_are_the_golden_test_key);
	return UNITY_END();
}
