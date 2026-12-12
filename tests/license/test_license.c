/**
 * @file test_license.c
 * @brief libs/license's check order and results (#162), against a fake verifier that
 *        counts its calls and records its arguments. The real signature check is
 *        test_license_vectors. Under sim-test-asan every certificate sits in an
 *        exact-size heap buffer, so a read past cert_len fails the run.
 */

#include "license.h"
#include "unity.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t MAC[LICENSE_MAC_SIZE] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01};
static const uint8_t OTHER_MAC[LICENSE_MAC_SIZE] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x02};

static int s_calls;
static license_verify_status_t s_status;
static const uint8_t *s_arg_key;
static const uint8_t *s_arg_message;
static size_t s_arg_len;
static const uint8_t *s_arg_signature;

static license_verify_status_t fake_verify(const uint8_t public_key[LICENSE_PUBKEY_SIZE], const uint8_t *message,
										   size_t message_len, const uint8_t signature[LICENSE_SIGNATURE_SIZE]) {
	s_calls++;
	s_arg_key = public_key;
	s_arg_message = message;
	s_arg_len = message_len;
	s_arg_signature = signature;
	return s_status;
}

static license_key_t s_keys[2];
static license_trust_t s_trust;

void setUp(void) {
	s_calls = 0;
	s_status = LICENSE_VERIFY_OK;
	s_arg_key = s_arg_message = s_arg_signature = NULL;
	s_arg_len = 0;
	memset(s_keys, 0, sizeof s_keys);
	s_keys[0].key_id = 0;
	memset(s_keys[0].public_key, 0xA0, LICENSE_PUBKEY_SIZE);
	s_trust.keys = s_keys;
	s_trust.key_count = 1;
	s_trust.verify = fake_verify;
}

void tearDown(void) {}

/** A heap copy of the template, exactly len bytes long. */
static uint8_t *make_cert(size_t len, uint8_t version, uint8_t key_id) {
	uint8_t *c = malloc(len);
	TEST_ASSERT_NOT_NULL(c);
	for (size_t i = 0; i < len; i++) {
		c[i] = (uint8_t)(0x30 + i);
	}
	if (len > 1) {
		c[0] = version;
		c[1] = key_id;
	}
	if (len >= LICENSE_CERT_SIZE) {
		memcpy(c + 2, MAC, LICENSE_MAC_SIZE);
		c[40] = 0x98;
		c[41] = 0xba;
		c[42] = 0xdc;
		c[43] = 0xfe;
	}
	return c;
}

static void assert_out_zero(const license_fields_t *out) {
	license_fields_t zero;
	memset(&zero, 0, sizeof zero);
	TEST_ASSERT_EQUAL_MEMORY(&zero, out, sizeof zero);
}

static license_fields_t dirty_out(void) {
	license_fields_t out;
	memset(&out, 0xEE, sizeof out);
	return out;
}

void test_null_cert_and_zero_length_are_missing(void) {
	license_fields_t out = dirty_out();
	TEST_ASSERT_EQUAL_INT(LICENSE_MISSING, license_check(NULL, 0, MAC, &s_trust, &out));
	TEST_ASSERT_EQUAL_INT(LICENSE_MISSING, license_check(NULL, LICENSE_CERT_SIZE, MAC, &s_trust, &out));
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	TEST_ASSERT_EQUAL_INT(LICENSE_MISSING, license_check(c, 0, MAC, &s_trust, &out));
	free(c);
	TEST_ASSERT_EQUAL_INT(0, s_calls);
	assert_out_zero(&out);
}

void test_every_wrong_length_is_bad_length(void) {
	for (size_t len = 1; len <= LICENSE_CERT_SIZE + 1; len++) {
		if (len == LICENSE_CERT_SIZE) {
			continue;
		}
		uint8_t *c = make_cert(len, 1, 0);
		license_fields_t out = dirty_out();
		TEST_ASSERT_EQUAL_INT_MESSAGE(LICENSE_BAD_LENGTH, license_check(c, len, MAC, &s_trust, &out), "length");
		assert_out_zero(&out);
		free(c);
	}
	TEST_ASSERT_EQUAL_INT(0, s_calls);
}

void test_unknown_version(void) {
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 255, 0);
	TEST_ASSERT_EQUAL_INT(LICENSE_UNKNOWN_VERSION, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	free(c);
	TEST_ASSERT_EQUAL_INT(0, s_calls);
}

void test_unknown_key(void) {
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 255);
	TEST_ASSERT_EQUAL_INT(LICENSE_UNKNOWN_KEY, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	free(c);
	TEST_ASSERT_EQUAL_INT(0, s_calls);
}

void test_empty_key_table_is_unknown_key(void) {
	s_trust.keys = NULL;
	s_trust.key_count = 0;
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	TEST_ASSERT_EQUAL_INT(LICENSE_UNKNOWN_KEY, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	free(c);
	TEST_ASSERT_EQUAL_INT(0, s_calls);
}

void test_bad_signature_passes_the_right_arguments(void) {
	s_status = LICENSE_VERIFY_BAD;
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	license_fields_t out = dirty_out();
	TEST_ASSERT_EQUAL_INT(LICENSE_BAD_SIGNATURE, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, &out));
	TEST_ASSERT_EQUAL_INT(1, s_calls);
	TEST_ASSERT_EQUAL_PTR(s_keys[0].public_key, s_arg_key);
	TEST_ASSERT_EQUAL_PTR(c, s_arg_message);
	TEST_ASSERT_EQUAL_UINT(44, s_arg_len);
	TEST_ASSERT_EQUAL_PTR(c + 44, s_arg_signature);
	assert_out_zero(&out);
	free(c);
}

void test_signature_is_checked_before_the_mac(void) {
	s_status = LICENSE_VERIFY_BAD;
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	TEST_ASSERT_EQUAL_INT(LICENSE_BAD_SIGNATURE, license_check(c, LICENSE_CERT_SIZE, OTHER_MAC, &s_trust, NULL));
	free(c);
}

void test_verify_failure_is_verify_error(void) {
	s_status = LICENSE_VERIFY_FAILED;
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	TEST_ASSERT_EQUAL_INT(LICENSE_VERIFY_ERROR, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	s_status = (license_verify_status_t)77;
	TEST_ASSERT_EQUAL_INT(LICENSE_VERIFY_ERROR, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	free(c);
}

void test_valid_parses_every_field(void) {
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	license_fields_t out = dirty_out();
	TEST_ASSERT_EQUAL_INT(LICENSE_VALID, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, &out));
	TEST_ASSERT_EQUAL_UINT8(1, out.version);
	TEST_ASSERT_EQUAL_UINT8(0, out.key_id);
	TEST_ASSERT_EQUAL_MEMORY(MAC, out.mac, LICENSE_MAC_SIZE);
	TEST_ASSERT_EQUAL_MEMORY(c + 8, out.license_id, LICENSE_ID_SIZE);
	TEST_ASSERT_EQUAL_MEMORY(c + 24, out.user_id, LICENSE_ID_SIZE);
	TEST_ASSERT_EQUAL_UINT32(4275878552u, out.issued_at);
	free(c);
}

void test_other_mac_is_wrong_device_with_fields(void) {
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	license_fields_t out = dirty_out();
	TEST_ASSERT_EQUAL_INT(LICENSE_WRONG_DEVICE, license_check(c, LICENSE_CERT_SIZE, OTHER_MAC, &s_trust, &out));
	TEST_ASSERT_EQUAL_MEMORY(MAC, out.mac, LICENSE_MAC_SIZE);
	TEST_ASSERT_EQUAL_MEMORY(c + 8, out.license_id, LICENSE_ID_SIZE);
	free(c);
}

void test_out_may_be_null(void) {
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	TEST_ASSERT_EQUAL_INT(LICENSE_VALID, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	TEST_ASSERT_EQUAL_INT(LICENSE_WRONG_DEVICE, license_check(c, LICENSE_CERT_SIZE, OTHER_MAC, &s_trust, NULL));
	free(c);
}

void test_key_is_found_by_id_not_position(void) {
	s_keys[0].key_id = 7;
	s_keys[1].key_id = 0;
	memset(s_keys[1].public_key, 0xB1, LICENSE_PUBKEY_SIZE);
	s_trust.key_count = 2;
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	TEST_ASSERT_EQUAL_INT(LICENSE_VALID, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	TEST_ASSERT_EQUAL_PTR(s_keys[1].public_key, s_arg_key);
	free(c);
}

void test_invalid_arguments(void) {
	uint8_t *c = make_cert(LICENSE_CERT_SIZE, 1, 0);
	license_fields_t out = dirty_out();
	TEST_ASSERT_EQUAL_INT(LICENSE_INVALID_ARG, license_check(c, LICENSE_CERT_SIZE, NULL, &s_trust, &out));
	assert_out_zero(&out);
	TEST_ASSERT_EQUAL_INT(LICENSE_INVALID_ARG, license_check(c, LICENSE_CERT_SIZE, MAC, NULL, NULL));
	s_trust.verify = NULL;
	TEST_ASSERT_EQUAL_INT(LICENSE_INVALID_ARG, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	s_trust.verify = fake_verify;
	s_trust.keys = NULL;
	s_trust.key_count = 1;
	TEST_ASSERT_EQUAL_INT(LICENSE_INVALID_ARG, license_check(c, LICENSE_CERT_SIZE, MAC, &s_trust, NULL));
	free(c);
	TEST_ASSERT_EQUAL_INT(0, s_calls);
}

void test_result_names(void) {
	TEST_ASSERT_EQUAL_STRING("valid", license_result_name(LICENSE_VALID));
	TEST_ASSERT_EQUAL_STRING("missing", license_result_name(LICENSE_MISSING));
	TEST_ASSERT_EQUAL_STRING("bad_length", license_result_name(LICENSE_BAD_LENGTH));
	TEST_ASSERT_EQUAL_STRING("unknown_version", license_result_name(LICENSE_UNKNOWN_VERSION));
	TEST_ASSERT_EQUAL_STRING("unknown_key", license_result_name(LICENSE_UNKNOWN_KEY));
	TEST_ASSERT_EQUAL_STRING("bad_signature", license_result_name(LICENSE_BAD_SIGNATURE));
	TEST_ASSERT_EQUAL_STRING("wrong_device", license_result_name(LICENSE_WRONG_DEVICE));
	TEST_ASSERT_EQUAL_STRING("verify_error", license_result_name(LICENSE_VERIFY_ERROR));
	TEST_ASSERT_EQUAL_STRING("invalid_arg", license_result_name(LICENSE_INVALID_ARG));
	TEST_ASSERT_EQUAL_STRING("unknown", license_result_name((license_result_t)99));
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_null_cert_and_zero_length_are_missing);
	RUN_TEST(test_every_wrong_length_is_bad_length);
	RUN_TEST(test_unknown_version);
	RUN_TEST(test_unknown_key);
	RUN_TEST(test_empty_key_table_is_unknown_key);
	RUN_TEST(test_bad_signature_passes_the_right_arguments);
	RUN_TEST(test_signature_is_checked_before_the_mac);
	RUN_TEST(test_verify_failure_is_verify_error);
	RUN_TEST(test_valid_parses_every_field);
	RUN_TEST(test_other_mac_is_wrong_device_with_fields);
	RUN_TEST(test_out_may_be_null);
	RUN_TEST(test_key_is_found_by_id_not_position);
	RUN_TEST(test_invalid_arguments);
	RUN_TEST(test_result_names);
	return UNITY_END();
}
