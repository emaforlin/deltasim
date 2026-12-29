// The signature of a downloaded firmware (#224), against images signed by ESP-IDF's
// espsecure.py (fixtures/README.md): only the expected key's signature over exactly these
// bytes passes, whatever the blocks themselves claim.

#include <unity.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "firmware_signature.h"
#include "fixture_file.h"
#include "release_key.h"
#include "telemetry_protocol.h"
#include "xfer_sha256.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

constexpr const char *kNotSigned = "it is not signed with the release key";

/* The image is 4096 bytes, so the signature sector starts there. */
constexpr size_t kSector = 4096;
constexpr size_t kBlock = 1216;
constexpr size_t kDigestOffset = 4;
constexpr size_t kKeyOffset = 36;
constexpr size_t kSignatureOffset = 812;
constexpr size_t kCrcOffset = 1196;

using Bytes = std::vector<uint8_t>;

void CopyBlock(const Bytes &from, size_t from_index, Bytes &to, size_t to_index) {
	std::copy_n(from.begin() + kSector + from_index * kBlock, kBlock, to.begin() + kSector + to_index * kBlock);
}

/* After a change inside block 0, so that it is still well formed. */
void RefreshCrc(Bytes &image) {
	const uint32_t crc = telemetry_crc32(&image[kSector], kCrcOffset);
	for (int i = 0; i < 4; i++)
		image[kSector + kCrcOffset + i] = static_cast<uint8_t>(crc >> (8 * i));
}

void Accepts(const Bytes &image, const std::string &key) {
	TEST_ASSERT_EQUAL_STRING("", CheckFirmwareSignature(image, key).c_str());
}

void Refuses(const Bytes &image, const std::string &key) {
	TEST_ASSERT_EQUAL_STRING(kNotSigned, CheckFirmwareSignature(image, key).c_str());
}

} // namespace

void test_accepts_espsecure_signature(void) {
	Accepts(FixtureBytes("signed.fw"), FixtureText("signed.pub.pem"));
	Accepts(FixtureBytes("signed_other.fw"), FixtureText("signed_other.pub.pem"));
}

void test_one_good_block_is_enough(void) {
	const std::string key = FixtureText("signed.pub.pem");
	const Bytes good = FixtureBytes("signed.fw");
	const Bytes other = FixtureBytes("signed_other.fw");
	for (size_t index = 1; index < 3; index++) {
		Bytes image = other;
		CopyBlock(good, 0, image, index);
		Accepts(image, key);
		image[kSector] = 0; // the first block is malformed
		Accepts(image, key);
	}
}

void test_refuses_an_unsigned_image(void) {
	const std::string key = FixtureText("signed.pub.pem");
	Bytes image = FixtureBytes("signed.fw");
	std::fill(image.begin() + kSector, image.end(), 0xFF);
	Refuses(image, key);
	image.resize(kSector);
	Refuses(image, key);
	Refuses({}, key);
}

void test_refuses_another_key(void) {
	Refuses(FixtureBytes("signed.fw"), FixtureText("signed_other.pub.pem"));
	/* A valid block that carries its own, unexpected key. */
	Refuses(FixtureBytes("signed_other.fw"), FixtureText("signed.pub.pem"));
}

/* The other key's signature in a block that claims the expected key. */
void test_refuses_a_block_that_claims_the_expected_key(void) {
	const Bytes good = FixtureBytes("signed.fw");
	Bytes image = FixtureBytes("signed_other.fw");
	std::copy(good.begin() + kSector + kKeyOffset, good.begin() + kSector + kSignatureOffset,
			  image.begin() + kSector + kKeyOffset);
	RefreshCrc(image);
	Refuses(image, FixtureText("signed.pub.pem"));
}

void test_refuses_a_changed_image(void) {
	const std::string key = FixtureText("signed.pub.pem");
	const Bytes good = FixtureBytes("signed.fw");
	for (const size_t at : {size_t{0}, size_t{2000}, kSector - 1}) {
		Bytes image = good;
		image[at] ^= 1;
		Refuses(image, key);
	}

	/* The block's digest follows the change: the signature is over the old one. */
	Bytes image = good;
	image[2000] ^= 1;
	xfer_sha256_t ctx;
	xfer_sha256_init(&ctx);
	xfer_sha256_update(&ctx, image.data(), kSector);
	xfer_sha256_final(&ctx, &image[kSector + kDigestOffset]);
	RefreshCrc(image);
	Refuses(image, key);
}

void test_refuses_a_changed_signature(void) {
	const std::string key = FixtureText("signed.pub.pem");
	const Bytes good = FixtureBytes("signed.fw");
	for (const size_t at : {kSignatureOffset, kSignatureOffset + 200, kCrcOffset - 1}) {
		Bytes image = good;
		image[kSector + at] ^= 1;
		Refuses(image, key); // the CRC no longer matches
		RefreshCrc(image);
		Refuses(image, key); // well formed: RSA refuses it
	}
}

void test_refuses_a_truncated_image(void) {
	const std::string key = FixtureText("signed.pub.pem");
	const Bytes good = FixtureBytes("signed.fw");
	for (const size_t size : {good.size() - 1, kSector + kBlock, kSector + 1, kSector, kSector - 1, size_t{1}})
		Refuses(Bytes(good.begin(), good.begin() + size), key);
	/* Whole sectors, but the front of the image is missing. */
	Refuses(Bytes(good.begin() + kSector, good.end()), key);
}

void test_an_unreadable_key_accepts_nothing(void) {
	const Bytes good = FixtureBytes("signed.fw");
	for (const char *key : {"", "not a key", "-----BEGIN PUBLIC KEY-----\nAAAA\n-----END PUBLIC KEY-----\n"})
		TEST_ASSERT_EQUAL_STRING("the release key cannot be read", CheckFirmwareSignature(good, key).c_str());
}

/* The compiled key is the configured file, and it can be read: kNotSigned, not the message above. */
void test_the_compiled_key(void) {
	const Bytes file = ReadBytes(EXPORTER_RELEASE_KEY);
	TEST_ASSERT_EQUAL_STRING(std::string(file.begin(), file.end()).c_str(), kReleaseKeyPem);
	Refuses(FixtureBytes("signed.fw"), kReleaseKeyPem);
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_accepts_espsecure_signature);
	RUN_TEST(test_one_good_block_is_enough);
	RUN_TEST(test_refuses_an_unsigned_image);
	RUN_TEST(test_refuses_another_key);
	RUN_TEST(test_refuses_a_block_that_claims_the_expected_key);
	RUN_TEST(test_refuses_a_changed_image);
	RUN_TEST(test_refuses_a_changed_signature);
	RUN_TEST(test_refuses_a_truncated_image);
	RUN_TEST(test_an_unreadable_key_accepts_nothing);
	RUN_TEST(test_the_compiled_key);
	return UNITY_END();
}
