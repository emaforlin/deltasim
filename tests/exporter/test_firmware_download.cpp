// The exporter's check and download of the published firmware (#128): FirmwareUpdater
// over a fake HttpClient. A manifest or a download that cannot be used gives one log
// line and no image; TakeVerified() gives exactly the bytes of a good one, once.

#include <unity.h>

#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "firmware_download.h"
#include "firmware_manifest.h"
#include "firmware_updater.h"
#include "fixture_file.h"
#include "io/xfer/firmware_image.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

const std::string kBase = "http://test/";
const std::string kManifestUrl = "http://test/latest/download/stable.json";
const std::string kImageUrl = "http://test/download/fw-v1.4.0/fw.bin";

class FakeHttp : public HttpClient {
public:
	HttpResponse Get(const std::string &url, size_t max_bytes, std::stop_token) override {
		std::lock_guard<std::mutex> lock(mutex);
		requests.push_back(url);
		const auto it = responses.find(url);
		if (it == responses.end())
			return {false, {}, "HTTP 404"};
		if (it->second.body.size() > max_bytes)
			return {false, {}, "larger than the limit"};
		return it->second;
	}

	std::mutex mutex;
	std::map<std::string, HttpResponse> responses;
	std::vector<std::string> requests;
};

struct Line {
	LogLevel level;
	std::string text;
};

/* An updater over a fake server, keeping what it logs. */
struct Rig {
	Rig() {
		auto fake = std::make_unique<FakeHttp>();
		http = fake.get();
		updater =
			std::make_unique<FirmwareUpdater>(std::move(fake), kBase, FixtureText("signed.pub.pem"),
											  [this](LogLevel level, const std::string &text) {
												  std::lock_guard<std::mutex> lock(mutex);
												  log.push_back({level, text});
											  });
	}

	std::vector<Line> Lines() {
		std::lock_guard<std::mutex> lock(mutex);
		return log;
	}

	std::mutex mutex;
	std::vector<Line> log;
	FakeHttp *http = nullptr;
	std::unique_ptr<FirmwareUpdater> updater; // last: its thread logs into the above
};

void WaitIdle(const FirmwareUpdater &updater) {
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (updater.Snapshot().state != FirmwareUpdaterSnapshot::State::kIdle) {
		TEST_ASSERT_TRUE_MESSAGE(std::chrono::steady_clock::now() < deadline, "the updater stayed busy");
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}

HttpResponse Ok(const std::vector<uint8_t> &body) { return {true, body, ""}; }

HttpResponse Ok(const std::string &body) { return Ok(std::vector<uint8_t>(body.begin(), body.end())); }

/* As in test_firmware_image.cpp: an ESP32-S3 application image. */
void put_u16(std::vector<uint8_t> &image, size_t at, uint16_t v) {
	image[at] = static_cast<uint8_t>(v);
	image[at + 1] = static_cast<uint8_t>(v >> 8);
}

void put_u32(std::vector<uint8_t> &image, size_t at, uint32_t v) {
	for (int i = 0; i < 4; i++)
		image[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

std::vector<uint8_t> make_image(size_t size, const char *version = "1.4.0") {
	std::vector<uint8_t> image(size, 0x5A);
	std::memset(image.data(), 0, kEspAppDescOffset + kEspAppDescSize);
	image[0] = kEspImageMagic;
	image[1] = 4; // segment count
	put_u16(image, kEspImageChipIdOffset, kEsp32S3ChipId);
	put_u32(image, kEspAppDescOffset, kEspAppDescMagic);
	std::memcpy(&image[kEspAppDescOffset + kEspAppDescVersionOffset], version, std::strlen(version));
	std::memcpy(&image[kEspAppDescOffset + kEspAppDescProjectOffset], "deltasim", 9);
	return image;
}

FirmwareManifest ManifestOf(const std::vector<uint8_t> &image) {
	FirmwareManifest m;
	m.version = "1.4.0";
	m.proto_major = 1;
	m.proto_minor = 2;
	m.layout = 2;
	m.path = "fw-v1.4.0/fw.bin";
	m.sha256 = Sha256Hex(image.data(), image.size());
	m.size = static_cast<uint32_t>(image.size());
	return m;
}

std::string ManifestJson(const FirmwareManifest &m, const char *product = "firmware") {
	return std::string("{\"product\": \"") + product + "\", \"version\": \"" + m.version +
		   "\", \"protocol\": {\"major\": 1, \"minor\": 2}, \"layout\": 2, \"path\": \"" + m.path +
		   "\", \"sha256\": \"" + m.sha256 + "\", \"size\": " + std::to_string(m.size) + "}";
}

FirmwareAction Action(const FirmwareUpdater &updater) {
	DashDeviceInfo dash;
	dash.fw_version = "1.3.0";
	dash.proto_major = 1;
	dash.proto_minor = 2;
	dash.layout = 2;
	return DecideFirmwareAction(dash, kExporterProtocol, updater.Snapshot().manifest).action;
}

/* Check `manifest_response`, expect no offer and exactly one log line. */
void CheckGivesNothing(const HttpResponse &manifest_response, LogLevel level) {
	Rig rig;
	rig.http->responses[kManifestUrl] = manifest_response;
	rig.updater->StartCheck();
	WaitIdle(*rig.updater);
	TEST_ASSERT_TRUE(rig.updater->Snapshot().checked);
	TEST_ASSERT_FALSE(rig.updater->Snapshot().manifest.has_value());
	TEST_ASSERT_EQUAL_INT(static_cast<int>(FirmwareAction::kNone), static_cast<int>(Action(*rig.updater)));
	TEST_ASSERT_FALSE(rig.updater->StartDownload());
	TEST_ASSERT_EQUAL_size_t(1, rig.Lines().size());
	TEST_ASSERT_EQUAL_INT(static_cast<int>(level), static_cast<int>(rig.Lines()[0].level));
}

/* A good check, then a download answering `response`: no image, and `error` once in the log. */
void DownloadFails(const FirmwareManifest &manifest, const HttpResponse &response, const std::string &reason) {
	Rig rig;
	rig.http->responses[kManifestUrl] = Ok(ManifestJson(manifest));
	rig.http->responses[kImageUrl] = response;
	rig.updater->StartCheck();
	WaitIdle(*rig.updater);
	TEST_ASSERT_TRUE(rig.updater->StartDownload());
	WaitIdle(*rig.updater);

	const std::string error = "Firmware 1.4.0: " + reason + "; nothing was sent to the dash.";
	TEST_ASSERT_FALSE(rig.updater->TakeVerified().has_value());
	TEST_ASSERT_EQUAL_STRING(error.c_str(), rig.updater->Snapshot().error.c_str());
	int errors = 0;
	for (const Line &line : rig.Lines()) {
		if (line.level != LogLevel::kError)
			continue;
		TEST_ASSERT_EQUAL_STRING(error.c_str(), line.text.c_str());
		errors++;
	}
	TEST_ASSERT_EQUAL_INT(1, errors);
}

} // namespace

void test_sha256_hex(void) {
	const uint8_t abc[] = {'a', 'b', 'c'};
	TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
							 Sha256Hex(abc, sizeof(abc)).c_str());
}

void test_downloaded_firmware_checks(void) {
	const std::vector<uint8_t> image = FixtureBytes("signed.fw");
	const std::string key = FixtureText("signed.pub.pem");
	const FirmwareManifest m = ManifestOf(image);
	TEST_ASSERT_EQUAL_STRING("", CheckDownloadedFirmware(image, m, key).c_str());

	TEST_ASSERT_EQUAL_STRING("the download is 8191 bytes, the manifest says 8192",
							 CheckDownloadedFirmware(make_image(8191), m, key).c_str());

	std::vector<uint8_t> changed = image;
	changed.back() ^= 1;
	const std::string sha =
		"its sha256 is " + Sha256Hex(changed.data(), changed.size()) + ", the manifest says " + m.sha256;
	TEST_ASSERT_EQUAL_STRING(sha.c_str(), CheckDownloadedFirmware(changed, m, key).c_str());

	/* The manifest's sha is this image's: only the version differs. */
	const std::vector<uint8_t> old = make_image(5000, "1.3.0");
	TEST_ASSERT_EQUAL_STRING("it is firmware 1.3.0, the manifest says 1.4.0",
							 CheckDownloadedFirmware(old, ManifestOf(old), key).c_str());

	const std::vector<uint8_t> junk(5000, 0x11);
	TEST_ASSERT_EQUAL_STRING(CheckFirmwareImage(junk).message.c_str(),
							 CheckDownloadedFirmware(junk, ManifestOf(junk), key).c_str());
	TEST_ASSERT_FALSE(CheckFirmwareImage(junk).ok());

	const std::vector<uint8_t> unsigned_image = make_image(8192);
	TEST_ASSERT_EQUAL_STRING("it is not signed with the release key",
							 CheckDownloadedFirmware(unsigned_image, ManifestOf(unsigned_image), key).c_str());
}

void test_a_bad_manifest_is_one_line_and_no_offer(void) {
	const FirmwareManifest m = ManifestOf(make_image(5000));
	CheckGivesNothing(Ok(std::string("{\"product\": \"firmware\"}")), LogLevel::kError);
	CheckGivesNothing(Ok(ManifestJson(m, "exporter")), LogLevel::kError);
	CheckGivesNothing(Ok(std::string("<html>")), LogLevel::kError);
}

void test_an_unreachable_server_is_one_line(void) {
	CheckGivesNothing({false, {}, "could not connect"}, LogLevel::kInfo);
}

void test_a_good_check_offers_the_update(void) {
	Rig rig;
	rig.http->responses[kManifestUrl] = Ok(ManifestJson(ManifestOf(make_image(5000))));
	rig.updater->StartCheck();
	WaitIdle(*rig.updater);
	TEST_ASSERT_EQUAL_INT(static_cast<int>(FirmwareAction::kOfferUpdate), static_cast<int>(Action(*rig.updater)));
	TEST_ASSERT_EQUAL_size_t(1, rig.Lines().size());
	TEST_ASSERT_EQUAL_STRING("Firmware check: 1.4.0 is published (protocol 1.2, layout 2).",
							 rig.Lines()[0].text.c_str());
}

void test_a_bad_download_is_dropped(void) {
	const std::vector<uint8_t> image = make_image(5000);
	const FirmwareManifest m = ManifestOf(image);

	DownloadFails(m, Ok(make_image(4999)), "the download is 4999 bytes, the manifest says 5000");

	std::vector<uint8_t> changed = image;
	changed.back() ^= 1;
	DownloadFails(m, Ok(changed),
				  "its sha256 is " + Sha256Hex(changed.data(), changed.size()) + ", the manifest says " + m.sha256);

	const std::vector<uint8_t> old = make_image(5000, "1.3.0");
	DownloadFails(ManifestOf(old), Ok(old), "it is firmware 1.3.0, the manifest says 1.4.0");

	DownloadFails(m, {false, {}, "HTTP 403"}, "HTTP 403");
}

/* Whoever replaces fw.bin and stable.json together passes every other check (#224). */
void test_a_download_without_the_release_signature_is_dropped(void) {
	const std::vector<uint8_t> unsigned_image = make_image(8192);
	DownloadFails(ManifestOf(unsigned_image), Ok(unsigned_image), "it is not signed with the release key");

	const std::vector<uint8_t> other_key = FixtureBytes("signed_other.fw");
	DownloadFails(ManifestOf(other_key), Ok(other_key), "it is not signed with the release key");
}

void test_a_good_download_is_taken_once(void) {
	const std::vector<uint8_t> image = FixtureBytes("signed.fw");
	Rig rig;
	rig.http->responses[kManifestUrl] = Ok(ManifestJson(ManifestOf(image)));
	rig.updater->StartCheck();
	WaitIdle(*rig.updater);
	TEST_ASSERT_TRUE(rig.updater->StartDownload()); // fails first, with no image served
	WaitIdle(*rig.updater);
	TEST_ASSERT_FALSE(rig.updater->Snapshot().error.empty());

	{
		std::lock_guard<std::mutex> lock(rig.http->mutex);
		rig.http->responses[kImageUrl] = Ok(image);
	}
	TEST_ASSERT_TRUE(rig.updater->StartDownload());
	WaitIdle(*rig.updater);
	TEST_ASSERT_TRUE(rig.updater->Snapshot().error.empty());

	const std::optional<VerifiedFirmware> verified = rig.updater->TakeVerified();
	TEST_ASSERT_TRUE(verified.has_value());
	TEST_ASSERT_EQUAL_STRING("1.4.0", verified->version.c_str());
	TEST_ASSERT_TRUE(verified->image == image);
	TEST_ASSERT_FALSE(rig.updater->TakeVerified().has_value());
}

/* A download that only ends when it is told to stop. */
class StuckHttp : public HttpClient {
public:
	HttpResponse Get(const std::string &url, size_t, std::stop_token stop) override {
		if (url == kManifestUrl)
			return Ok(ManifestJson(ManifestOf(make_image(5000))));
		while (!stop.stop_requested())
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		return {false, {}, "stopped"};
	}
};

void test_a_download_can_be_cancelled(void) {
	FirmwareUpdater updater(std::make_unique<StuckHttp>(), kBase, FixtureText("signed.pub.pem"),
							[](LogLevel, const std::string &) {});
	updater.CancelDownload(); /* nothing runs */
	updater.StartCheck();
	WaitIdle(updater);
	TEST_ASSERT_TRUE(updater.StartDownload());
	updater.CancelDownload();
	WaitIdle(updater);
	TEST_ASSERT_FALSE(updater.TakeVerified().has_value());
	TEST_ASSERT_EQUAL_STRING("Firmware 1.4.0: stopped; nothing was sent to the dash.",
							 updater.Snapshot().error.c_str());
}

void test_the_check_runs_once(void) {
	Rig rig;
	rig.updater->StartCheck();
	WaitIdle(*rig.updater);
	rig.updater->StartCheck();
	WaitIdle(*rig.updater);
	std::lock_guard<std::mutex> lock(rig.http->mutex);
	TEST_ASSERT_EQUAL_size_t(1, rig.http->requests.size());
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_sha256_hex);
	RUN_TEST(test_downloaded_firmware_checks);
	RUN_TEST(test_a_bad_manifest_is_one_line_and_no_offer);
	RUN_TEST(test_an_unreachable_server_is_one_line);
	RUN_TEST(test_a_good_check_offers_the_update);
	RUN_TEST(test_a_bad_download_is_dropped);
	RUN_TEST(test_a_download_without_the_release_signature_is_dropped);
	RUN_TEST(test_a_good_download_is_taken_once);
	RUN_TEST(test_a_download_can_be_cancelled);
	RUN_TEST(test_the_check_runs_once);
	return UNITY_END();
}
