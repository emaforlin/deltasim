// The server of --ipc (#230): each command's answer and effect, the events, the
// firmware's download and install, and quitting. The updater is the real one over a
// fake HTTP client; the session and the devices are a fake. Every line written is
// checked to be one JSON object.

#include <unity.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "cJSON.h"
#include "firmware_download.h"
#include "fixture_file.h"
#include "ipc_server.h"

namespace fs = std::filesystem;
using namespace std::chrono_literals;

void setUp(void) {}
void tearDown(void) {}

namespace {

/* What the fake HTTP clients answer with, whichever updater holds them. */
struct FakeServer {
	std::mutex mutex;
	std::vector<std::string> requests;
	std::atomic<bool> hold_manifest{false};
	std::atomic<bool> hold_image{false}; /* the image does not arrive until false */
	std::atomic<bool> image_fails{false};

	size_t Requests() {
		std::lock_guard<std::mutex> lock(mutex);
		return requests.size();
	}
};

HttpResponse Ok(const std::string &body) { return {true, {body.begin(), body.end()}, ""}; }

std::string Manifest() {
	const std::vector<uint8_t> image = FixtureBytes("signed.fw");
	return "{\"product\": \"firmware\", \"version\": \"1.4.0\", \"protocol\": {\"major\": 1, \"minor\": 2}, "
		   "\"layout\": 2, \"path\": \"fw-v1.4.0/fw.bin\", \"sha256\": \"" +
		   Sha256Hex(image.data(), image.size()) + "\", \"size\": " + std::to_string(image.size()) + "}";
}

/* Answers by the end of the path, wherever the check looks. */
class FakeHttp : public HttpClient {
public:
	explicit FakeHttp(FakeServer &server) : server(server) {}

	HttpResponse Get(const std::string &url, size_t, std::stop_token stop) override {
		{
			std::lock_guard<std::mutex> lock(server.mutex);
			server.requests.push_back(url);
		}
		if (url.find("releases.json") != std::string::npos)
			return Ok(R"([{"tag_name":"fw-v1.4.0","draft":false,"prerelease":false}])");
		if (url.ends_with("stable.json")) {
			while (server.hold_manifest && !stop.stop_requested())
				std::this_thread::sleep_for(1ms);
			return Ok(Manifest());
		}
		if (!url.ends_with("fw.bin"))
			return {false, {}, "HTTP 404"};
		while (server.hold_image && !stop.stop_requested())
			std::this_thread::sleep_for(1ms);
		if (stop.stop_requested())
			return {false, {}, "stopped"};
		if (server.image_fails)
			return {false, {}, "HTTP 403"};
		return {true, FixtureBytes("signed.fw"), ""};
	}

	FakeServer &server;
};

class FakeBackend : public IpcBackend {
public:
	bool Start(const ExporterConfig &config) override {
		calls.push_back("start");
		started = config;
		if (!start_error.empty()) {
			log->Add(LogLevel::kInfo, "trying");
			log->Add(LogLevel::kError, start_error);
			return false;
		}
		status.running = true;
		status.serial = SerialState::kOpen;
		return true;
	}
	void Stop() override {
		calls.push_back("stop");
		status = SessionStatus{};
	}
	SessionStatus Status() const override { return status; }
	void Send(PendingCommand command) override {
		calls.push_back("send " + DescribeCommand(command));
	}
	bool CommandsQueued() const override { return queued; }
	void SetBindings(const ScreenBindings &bindings) override {
		calls.push_back("bindings " + bindings.key_next);
	}
	void UpdateFirmware(std::vector<uint8_t> image, std::string label) override {
		calls.push_back("update " + label);
		sent_image = std::move(image);
	}
	void CancelFirmwareUpdate() override { calls.push_back("cancel update"); }
	std::vector<ComPortInfo> SerialPorts() override { return {{"COM5", "CH340 (COM5)"}}; }
	std::vector<JoystickInfo> Joysticks() override { return {{0, "Wheel"}}; }
	void StartCapture(CaptureTarget target) override {
		calls.push_back(target == CaptureTarget::kKey ? "capture key" : "capture button");
	}
	void CancelCapture() override { calls.push_back("cancel capture"); }
	std::optional<int> PollKey() override { return std::exchange(key, std::nullopt); }
	std::optional<CapturedButton> PollButton() override { return std::exchange(button, std::nullopt); }

	LogBuffer *log = nullptr;
	SessionStatus status;
	std::vector<std::string> calls;
	std::string start_error;
	ExporterConfig started;
	std::vector<uint8_t> sent_image;
	std::optional<int> key;
	std::optional<CapturedButton> button;
	bool queued = false; /* the worker has not taken a command yet */
};

fs::path FreshDirectory() {
	static int number = 0;
	const fs::path dir = fs::temp_directory_path() /
						 ("test_ipc_server_" +
						  std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" +
						  std::to_string(number++));
	fs::create_directories(dir);
	return dir;
}

std::string Member(const std::string &line, const char *name) {
	cJSON *json = cJSON_Parse(line.c_str());
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, name);
	const std::string value = cJSON_IsString(item) ? item->valuestring : "";
	cJSON_Delete(json);
	return value;
}

struct Rig {
	explicit Rig(const std::string &settings = "", fs::path path = {}) : dir(FreshDirectory()) {
		config_path = path.empty() ? dir / "exporter.json" : dir / path;
		if (!settings.empty())
			std::ofstream(config_path) << settings;
		backend.log = &log;
		IpcServer::Options options;
		options.config_path = config_path;
		options.make_updater = [this] {
			return std::make_unique<FirmwareUpdater>(std::make_unique<FakeHttp>(http), "http://test/",
													 FixtureText("signed.pub.pem"), log.Sink());
		};
		options.clock = [this] { return now; };
		options.write_line = [this](const std::string &line) {
			TEST_ASSERT_TRUE_MESSAGE(line.find('\n') == std::string::npos, line.c_str());
			cJSON *json = cJSON_Parse(line.c_str());
			TEST_ASSERT_TRUE_MESSAGE(cJSON_IsObject(json), line.c_str());
			TEST_ASSERT_TRUE_MESSAGE(cJSON_GetObjectItemCaseSensitive(json, "event") != nullptr, line.c_str());
			cJSON_Delete(json);
			lines.push_back(line);
		};
		server = std::make_unique<IpcServer>(backend, log, options);
		server->Begin();
	}
	~Rig() {
		server.reset();
		std::error_code ignored;
		fs::remove_all(dir, ignored);
	}

	void Type(const std::string &line) { server->OnInput(line + "\n"); }
	bool Tick() {
		now += 16ms;
		return server->Tick();
	}

	std::vector<std::string> Events(const std::string &event) const {
		std::vector<std::string> found;
		for (const std::string &line : lines)
			if (Member(line, "event") == event)
				found.push_back(line);
		return found;
	}
	std::string Last(const std::string &event) const {
		const std::vector<std::string> found = Events(event);
		return found.empty() ? "" : found.back();
	}
	/* The answer to `line`: the first reply or error it gives. */
	std::string Ask(const std::string &line) {
		const size_t before = lines.size();
		Type(line);
		for (size_t i = before; i < lines.size(); i++) {
			const std::string event = Member(lines[i], "event");
			if (event == "reply" || event == "error")
				return lines[i];
		}
		return "";
	}
	void Replies(const std::string &line) {
		const std::string answer = Ask(line);
		TEST_ASSERT_EQUAL_STRING_MESSAGE("reply", Member(answer, "event").c_str(), (line + " → " + answer).c_str());
	}
	void Refuses(const std::string &line, const char *code) {
		const std::string answer = Ask(line);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(code, Member(answer, "code").c_str(), (line + " → " + answer).c_str());
	}

	void TickUntil(const std::function<bool()> &done) {
		const auto deadline = std::chrono::steady_clock::now() + 2s;
		while (!done()) {
			TEST_ASSERT_TRUE_MESSAGE(std::chrono::steady_clock::now() < deadline, "it never happened");
			std::this_thread::sleep_for(1ms);
			Tick();
		}
	}
	std::string Phase() const { return Member(Last("firmware"), "phase"); }
	void TickUntilPhase(const char *phase) {
		TickUntil([&] { return Phase() == phase; });
	}

	/* A dash on 1.3.0, connected. */
	void Connect() {
		Replies(R"({"cmd":"start"})");
		DashDeviceInfo info;
		info.fw_version = "1.3.0";
		info.proto_major = 1;
		info.proto_minor = 2;
		info.layout = 2;
		backend.status.dash_info = info;
		backend.status.dash = FormatDashInfo(info);
		Tick();
	}
	void Check() {
		Replies(R"({"cmd":"check_firmware"})");
		TickUntilPhase("checked");
	}
	/* What the session reports: a new number each time. */
	void Report(FirmwareReport::Outcome outcome) {
		backend.status.firmware_report.number++;
		backend.status.firmware_report.outcome = outcome;
		backend.status.firmware_report.version = "1.4.0";
		backend.status.firmware_report.message = "m";
	}
	size_t Calls(const std::string &prefix) const {
		size_t count = 0;
		for (const std::string &call : backend.calls)
			if (call.starts_with(prefix))
				count++;
		return count;
	}
	std::vector<std::string> Outcomes() const {
		std::vector<std::string> outcomes;
		for (const std::string &line : Events("result"))
			outcomes.push_back(Member(line, "outcome"));
		return outcomes;
	}

	fs::path dir;
	fs::path config_path;
	LogBuffer log;
	FakeServer http;
	FakeBackend backend;
	std::chrono::milliseconds now{1000};
	std::vector<std::string> lines;
	std::unique_ptr<IpcServer> server; /* last: its updater logs into the above */
};

using Strings = std::vector<std::string>;

bool Contains(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

} // namespace

void test_hello_comes_first_then_the_state_and_the_firmware(void) {
	Rig rig(R"({"game":"f1"})");
	rig.Tick();
	TEST_ASSERT_EQUAL_STRING("hello", Member(rig.lines[0], "event").c_str());
	TEST_ASSERT_EQUAL_size_t(1, rig.Events("state").size());
	TEST_ASSERT_EQUAL_STRING("unchecked", rig.Phase().c_str());
	/* The settings file and what was wrong with it, before the state. */
	TEST_ASSERT_EQUAL_size_t(2, rig.Events("log").size());
	TEST_ASSERT_EQUAL_STRING("error", Member(rig.Events("log")[1], "level").c_str());
	TEST_ASSERT_EQUAL_STRING("log", Member(rig.lines[1], "event").c_str());
}

void test_nothing_starts_on_its_own(void) {
	Rig rig(R"({"autostart_streaming":true,"check_updates":true})");
	for (int i = 0; i < 20; i++)
		rig.Tick();
	TEST_ASSERT_TRUE(rig.backend.calls.empty());
	TEST_ASSERT_EQUAL_size_t(0, rig.http.Requests());
}

void test_start_and_stop(void) {
	Rig rig(R"({"port":"COM5","record_path":"a.trec"})");
	TEST_ASSERT_EQUAL_STRING(R"({"event":"reply","cmd":"start","id":7})", rig.Ask(R"({"cmd":"start","id":7})").c_str());
	TEST_ASSERT_EQUAL_STRING("COM5", rig.backend.started.port.c_str());
	TEST_ASSERT_EQUAL_STRING("", rig.backend.started.record_path.c_str()); /* recording is off */
	rig.Replies(R"({"cmd":"start"})");                                     /* restarts */
	rig.Replies(R"({"cmd":"set_settings","settings":{"record_enabled":true}})");
	rig.Replies(R"({"cmd":"start"})");
	TEST_ASSERT_EQUAL_STRING("a.trec", rig.backend.started.record_path.c_str());
	rig.Replies(R"({"cmd":"stop"})");
	rig.Replies(R"({"cmd":"stop"})");
	TEST_ASSERT_EQUAL_size_t(3, rig.Calls("start"));
	TEST_ASSERT_EQUAL_size_t(2, rig.Calls("stop"));

	rig.Replies(R"({"cmd":"set_settings","settings":{"record_path":""}})");
	rig.Refuses(R"({"cmd":"start"})", "bad_settings");
	rig.Replies(R"({"cmd":"set_settings","settings":{"record_enabled":false}})");
	rig.backend.start_error = "Failed to open serial port COM5.";
	const std::string answer = rig.Ask(R"({"cmd":"start","id":2})");
	TEST_ASSERT_EQUAL_STRING(
		R"({"event":"error","cmd":"start","id":2,"code":"start_failed","message":"Failed to open serial port COM5."})",
		answer.c_str());

	rig.backend.status.updating_firmware = true;
	rig.Refuses(R"({"cmd":"start"})", "busy");
	rig.Refuses(R"({"cmd":"stop"})", "busy");
}

void test_send(void) {
	Rig rig;
	rig.Refuses(R"({"cmd":"send","line":""})", "bad_line");
	rig.Refuses(R"({"cmd":"send","line":"help"})", "bad_line");
	rig.Refuses(R"({"cmd":"send","line":"dance"})", "bad_line");
	rig.Refuses(R"({"cmd":"send","line":"next"})", "not_running");
	rig.Replies(R"({"cmd":"start"})");

	rig.Replies(R"({"cmd":"send","line":"next","id":3})");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("send CYCLE_SCREEN"));
	TEST_ASSERT_TRUE(rig.Events("settings").empty());

	rig.Replies(R"({"cmd":"send","line":"skin gt3"})");
	TEST_ASSERT_TRUE(Contains(rig.Last("settings"), R"("recent_skins":["gt3"])"));
	TEST_ASSERT_EQUAL_STRING("gt3", LoadConfigFile(rig.config_path).config.recent_skins.at(0).c_str());
	rig.Replies(R"({"cmd":"send","line":"skin gt3"})"); /* the list is the same */
	TEST_ASSERT_EQUAL_size_t(1, rig.Events("settings").size());

	rig.Refuses(R"({"cmd":"send","line":"update-fw /nothing/here.bin"})", "no_file");
	rig.backend.status.awaiting_install_verdict = true;
	rig.Replies(R"({"cmd":"send","line":"next"})");
	rig.Refuses(R"({"cmd":"send","line":"update-fw x.bin"})", "busy");
	rig.backend.status.awaiting_install_verdict = false;

	const std::string path = EXPORTER_FIXTURES_DIR "/signed.fw";
	rig.Replies("{\"cmd\":\"send\",\"line\":\"update-fw " + path + "\"}");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("update " + path));
	TEST_ASSERT_TRUE(rig.backend.sent_image == FixtureBytes("signed.fw"));
	/* Queued: nothing else reaches the port. */
	rig.Refuses(R"({"cmd":"send","line":"next"})", "busy");
	rig.Refuses(R"({"cmd":"stop"})", "busy");
	rig.Report(FirmwareReport::Outcome::kNotStarted);
	rig.Tick();
	rig.Replies(R"({"cmd":"send","line":"next"})");
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"not_started"});
}

void test_settings(void) {
	Rig rig;
	TEST_ASSERT_TRUE(Contains(rig.Ask(R"({"cmd":"get_settings","id":1})"), R"("settings":{"version":1,)"));
	const std::string answer = rig.Ask(R"({"cmd":"set_settings","settings":{"port":"COM7"}})");
	TEST_ASSERT_TRUE(Contains(answer, R"("port":"COM7")"));
	TEST_ASSERT_EQUAL_STRING("COM7", LoadConfigFile(rig.config_path).config.exporter.port.c_str());
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("bindings"));

	/* "auto" (#229) is a port like any other here: saved, and handed to the session. */
	rig.Replies(R"({"cmd":"set_settings","settings":{"port":"auto"}})");
	rig.Replies(R"({"cmd":"start"})");
	TEST_ASSERT_EQUAL_STRING("auto", rig.backend.started.port.c_str());
	rig.Replies(R"({"cmd":"stop"})");
	rig.Replies(R"({"cmd":"set_settings","settings":{"port":"COM7"}})");

	rig.Replies(R"({"cmd":"set_settings","settings":{"bindings":{"key_next":"F9"}}})");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("bindings F9"));

	rig.Refuses(R"({"cmd":"set_settings","settings":{"port":"COM1","game":"f1"}})", "bad_settings");
	TEST_ASSERT_TRUE(Contains(rig.Ask(R"({"cmd":"get_settings"})"), R"("port":"COM7")"));
}

void test_a_save_that_fails_keeps_the_change(void) {
	/* The settings' directory cannot be made: a file has its name. */
	Rig rig("", "blocked/exporter.json");
	std::ofstream(rig.dir / "blocked") << "x";
	rig.Refuses(R"({"cmd":"set_settings","settings":{"port":"COM7"}})", "save_failed");
	TEST_ASSERT_TRUE(Contains(rig.Ask(R"({"cmd":"get_settings"})"), R"("port":"COM7")"));

	rig.Replies(R"({"cmd":"start"})");
	rig.Replies(R"({"cmd":"send","line":"skin gt3"})");
	rig.Tick();
	TEST_ASSERT_TRUE(Contains(rig.Last("log"), "Could not save the settings to "));
}

void test_the_lists(void) {
	Rig rig;
	TEST_ASSERT_TRUE(Contains(rig.Ask(R"({"cmd":"list_ports"})"), R"("ports":[{"port":"COM5",)"));
	TEST_ASSERT_TRUE(Contains(rig.Ask(R"({"cmd":"list_joysticks"})"), R"("joysticks":[{"id":0,"name":"Wheel"}])"));
}

void test_capture(void) {
	Rig rig;
	rig.Replies(R"({"cmd":"cancel_capture"})");
	TEST_ASSERT_TRUE(rig.Events("captured").empty());

	rig.Replies(R"({"cmd":"capture","target":"key"})");
	rig.Tick();
	TEST_ASSERT_TRUE(rig.Events("captured").empty());
	rig.backend.key = 0x78;
	rig.Tick();
	TEST_ASSERT_EQUAL_STRING(R"({"event":"captured","target":"key","key":"F9"})", rig.Last("captured").c_str());

	rig.Replies(R"({"cmd":"capture","target":"key"})");
	rig.backend.key = kCaptureCancelled; /* Esc */
	rig.Tick();
	TEST_ASSERT_TRUE(Contains(rig.Last("captured"), R"("cancelled":true)"));

	rig.Replies(R"({"cmd":"capture","target":"key"})");
	rig.Replies(R"({"cmd":"capture","target":"button"})");
	TEST_ASSERT_EQUAL_STRING(R"({"event":"captured","target":"key","cancelled":true})", rig.Last("captured").c_str());
	rig.backend.button = CapturedButton{1, 4};
	rig.Tick();
	TEST_ASSERT_EQUAL_STRING(R"({"event":"captured","target":"button","button":4,"joystick":1})",
							 rig.Last("captured").c_str());

	rig.Replies(R"({"cmd":"capture","target":"button"})");
	rig.Replies(R"({"cmd":"cancel_capture"})");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("cancel capture"));
	TEST_ASSERT_EQUAL_size_t(5, rig.Events("captured").size());
}

void test_a_bad_line_does_not_stop_the_server(void) {
	Rig rig;
	rig.Refuses("{", "bad_json");
	rig.Refuses(R"({"cmd":"fly"})", "unknown_command");
	rig.Refuses(std::string(kIpcMaxLine + 1, 'x'), "line_too_long");
	const size_t before = rig.lines.size();
	rig.Type("");
	rig.Type("   \r");
	TEST_ASSERT_EQUAL_size_t(before, rig.lines.size());
	rig.Replies(R"({"cmd":"list_ports"})");
	TEST_ASSERT_EQUAL_size_t(3, rig.Events("error").size());
	TEST_ASSERT_TRUE(rig.Tick());
}

void test_state_is_sent_only_when_it_changes(void) {
	Rig rig;
	rig.Tick();
	rig.Tick();
	TEST_ASSERT_EQUAL_size_t(1, rig.Events("state").size());
	TEST_ASSERT_EQUAL_size_t(1, rig.Events("firmware").size());
	rig.Replies(R"({"cmd":"start"})");
	rig.Tick();
	rig.Tick();
	TEST_ASSERT_EQUAL_size_t(2, rig.Events("state").size());
}

void test_log_lines_are_sent_once(void) {
	Rig rig;
	rig.Tick();
	rig.log.Add(LogLevel::kError, "one\ntwo");
	rig.log.Add(LogLevel::kDash, "dash: not sent");
	rig.Tick();
	rig.Tick();
	TEST_ASSERT_EQUAL_size_t(3, rig.Events("log").size()); /* the settings path, one, two */
	TEST_ASSERT_EQUAL_STRING(R"({"event":"log","level":"error","text":"two"})", rig.Last("log").c_str());
}

void test_telemetry_is_at_most_ten_a_second(void) {
	Rig rig;
	rig.Replies(R"({"cmd":"start"})");
	rig.Tick();
	TEST_ASSERT_TRUE(rig.Events("telemetry").empty()); /* no frame yet */
	for (int i = 0; i < 63; i++) {                     /* 1008 ms */
		rig.backend.status.frames++;
		rig.Tick();
	}
	const size_t sent = rig.Events("telemetry").size();
	TEST_ASSERT_TRUE(sent >= 8 && sent <= 10);

	for (int i = 0; i < 63; i++)
		rig.Tick(); /* the last frame may still be owed */
	const size_t owed = rig.Events("telemetry").size();
	TEST_ASSERT_TRUE(owed <= sent + 1);
	for (int i = 0; i < 63; i++)
		rig.Tick();
	TEST_ASSERT_EQUAL_size_t(owed, rig.Events("telemetry").size());
}

void test_one_command_downloads_and_installs(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	TEST_ASSERT_TRUE(Contains(rig.Last("firmware"), R"("offer":{"version":"1.4.0","action":"update",)"));

	rig.http.hold_image = true;
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.TickUntilPhase("downloading");
	rig.http.hold_image = false;
	rig.TickUntilPhase("sending");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("update firmware 1.4.0"));
	TEST_ASSERT_TRUE(rig.backend.sent_image == FixtureBytes("signed.fw"));

	rig.backend.status.updating_firmware = true;
	rig.backend.status.firmware_total = 8192;
	rig.Tick();
	rig.Tick();
	rig.backend.status.firmware_acked = 4096;
	rig.Tick();
	TEST_ASSERT_EQUAL_size_t(2, rig.Events("progress").size());
	TEST_ASSERT_EQUAL_STRING(R"({"event":"progress","acked":4096,"total":8192})", rig.Last("progress").c_str());

	rig.backend.status.updating_firmware = false;
	rig.backend.status.awaiting_install_verdict = true;
	rig.Report(FirmwareReport::Outcome::kAccepted);
	rig.Tick();
	TEST_ASSERT_EQUAL_STRING("testing", rig.Phase().c_str());
	rig.Refuses(R"({"cmd":"install_firmware"})", "busy");

	rig.backend.status.awaiting_install_verdict = false;
	rig.Report(FirmwareReport::Outcome::kInstalled);
	rig.Tick();
	rig.Tick();
	TEST_ASSERT_TRUE(rig.Outcomes() == (Strings{"accepted", "installed"}));

	Strings phases;
	for (const std::string &line : rig.Events("firmware"))
		/* "checking" may be over before a Tick() sees it: test_a_second_check_asks_again. */
		if (Member(line, "phase") != "checking" && (phases.empty() || phases.back() != Member(line, "phase")))
			phases.push_back(Member(line, "phase"));
	TEST_ASSERT_TRUE(phases == (Strings{"unchecked", "checked", "downloading", "sending", "testing", "checked"}));
}

void test_a_download_is_kept_and_installed_later(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.Replies(R"({"cmd":"download_firmware"})");
	rig.TickUntilPhase("downloaded");
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("update"));
	const size_t requests = rig.http.Requests();
	rig.Replies(R"({"cmd":"install_firmware"})");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("update firmware 1.4.0"));
	TEST_ASSERT_EQUAL_size_t(requests, rig.http.Requests());
}

void test_the_firmware_commands_refuse(void) {
	Rig rig;
	rig.Refuses(R"({"cmd":"download_firmware"})", "no_update");
	rig.Refuses(R"({"cmd":"install_firmware"})", "not_running");
	rig.Check();
	/* A manifest and no dash. */
	TEST_ASSERT_TRUE(Contains(rig.Last("firmware"), R"("action":"no_dash","message":"")"));
	rig.Replies(R"({"cmd":"start"})");
	rig.Refuses(R"({"cmd":"install_firmware"})", "no_update"); /* it has not answered */

	rig.Connect();
	rig.backend.status.telemetry_live = true;
	rig.Refuses(R"({"cmd":"install_firmware"})", "telemetry_live");
	rig.backend.status.telemetry_live = false;
	rig.backend.status.dash_info->fw_version = "1.4.0";
	const std::string answer = rig.Ask(R"({"cmd":"install_firmware"})");
	TEST_ASSERT_EQUAL_STRING("no_update", Member(answer, "code").c_str());
	TEST_ASSERT_FALSE(Member(answer, "message").empty());

	rig.backend.status.dash_info->fw_version = "1.3.0";
	rig.http.hold_image = true;
	rig.Replies(R"({"cmd":"download_firmware"})");
	rig.Refuses(R"({"cmd":"download_firmware"})", "busy");
	rig.Refuses(R"({"cmd":"check_firmware"})", "busy");
	rig.Refuses(R"({"cmd":"install_firmware"})", "busy");
}

void test_a_second_image_is_refused_while_an_install_downloads(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.http.hold_image = true;
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.Refuses("{\"cmd\":\"send\",\"line\":\"update-fw " EXPORTER_FIXTURES_DIR "/signed.fw\"}", "busy");
	rig.Replies(R"({"cmd":"send","line":"next"})");
}

void test_telemetry_coming_back_during_the_download_stops_the_install(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.http.hold_image = true;
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.backend.status.telemetry_live = true;
	rig.http.hold_image = false;
	rig.TickUntil([&] { return !rig.Events("result").empty(); });
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"not_started"});
	TEST_ASSERT_TRUE(Contains(rig.Last("result"), "telemetry is live"));
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("update"));
}

void test_a_failed_download_is_reported(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.http.image_fails = true;
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.TickUntil([&] { return !rig.Events("result").empty(); });
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"not_started"});
	TEST_ASSERT_TRUE(Contains(rig.Last("result"), "HTTP 403"));
	TEST_ASSERT_TRUE(Contains(rig.Last("firmware"), "HTTP 403"));
	TEST_ASSERT_EQUAL_STRING("checked", rig.Phase().c_str());
}

void test_cancel_during_the_download(void) {
	Rig rig;
	rig.Refuses(R"({"cmd":"cancel"})", "nothing_to_cancel");
	rig.Connect();
	rig.Check();
	rig.http.hold_image = true;
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.TickUntilPhase("downloading");
	rig.Replies(R"({"cmd":"cancel"})");
	rig.TickUntilPhase("checked");
	rig.Tick();
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"cancelled"});
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("update"));
	rig.Refuses(R"({"cmd":"cancel"})", "nothing_to_cancel");

	rig.http.hold_image = false;
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.TickUntilPhase("sending");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("update firmware 1.4.0"));
}

void test_cancel_during_the_transfer(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.TickUntilPhase("sending");
	rig.backend.status.updating_firmware = true;
	rig.Replies(R"({"cmd":"cancel"})");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("cancel update"));
	rig.backend.status.updating_firmware = false;
	rig.Report(FirmwareReport::Outcome::kCancelled);
	rig.Tick();
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"cancelled"});

	rig.Replies(R"({"cmd":"install_firmware"})"); /* downloads again */
	rig.TickUntilPhase("sending");
	TEST_ASSERT_EQUAL_size_t(2, rig.Calls("update firmware 1.4.0"));
}

void test_a_verdict_does_not_end_the_next_install(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.Replies(R"({"cmd":"download_firmware"})");
	rig.TickUntilPhase("downloaded");
	/* The last update's verdict lands, and the install comes before the next Tick(). */
	rig.Report(FirmwareReport::Outcome::kInstalled);
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.Tick();
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"installed"});
	rig.Refuses(R"({"cmd":"stop"})", "busy");
	rig.Type(R"({"cmd":"quit"})");
	TEST_ASSERT_TRUE(rig.Tick());
}

void test_closing_stdin_waits_for_the_transfer(void) {
	Rig rig;
	rig.Replies(R"({"cmd":"start"})");
	/* The last line has no '\n'. */
	rig.server->OnInput("{\"cmd\":\"send\",\"line\":\"update-fw " EXPORTER_FIXTURES_DIR "/signed.fw\"}");
	rig.server->OnInputClosed();
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("update"));
	TEST_ASSERT_TRUE(rig.Tick()); /* queued */
	rig.server->OnInputClosed();
	rig.backend.status.updating_firmware = true;
	TEST_ASSERT_TRUE(rig.Tick()); /* sending */

	rig.Refuses(R"({"cmd":"start"})", "quitting");
	rig.Refuses(R"({"cmd":"quit"})", "quitting");
	rig.Replies(R"({"cmd":"cancel"})");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("cancel update"));
	TEST_ASSERT_TRUE(rig.Tick());

	rig.backend.status.updating_firmware = false;
	rig.backend.status.awaiting_install_verdict = true; /* not waited for */
	rig.Report(FirmwareReport::Outcome::kAccepted);
	TEST_ASSERT_FALSE(rig.Tick());
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"accepted"});
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("start"));
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("stop"));
}

void test_closing_stdin_ends_an_idle_server(void) {
	Rig rig;
	TEST_ASSERT_TRUE(rig.Tick());
	rig.server->OnInputClosed();
	TEST_ASSERT_FALSE(rig.Tick());

	Rig quit;
	quit.Replies(R"({"cmd":"quit","id":1})");
	TEST_ASSERT_FALSE(quit.Tick());
}

void test_closing_stdin_drops_a_download(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.http.hold_image = true; /* it never arrives: only being stopped ends it */
	rig.Replies(R"({"cmd":"install_firmware"})");
	rig.server->OnInputClosed();
	TEST_ASSERT_FALSE(rig.Tick());
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"cancelled"});
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("update"));
}

void test_closing_stdin_does_not_wait_for_the_self_test(void) {
	Rig rig;
	rig.Replies(R"({"cmd":"start"})");
	rig.backend.status.awaiting_install_verdict = true;
	rig.server->OnInputClosed();
	TEST_ASSERT_FALSE(rig.Tick());
}

void test_an_install_is_checked_against_the_dash_that_is_there_when_the_download_ends(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.http.hold_image = true;
	rig.Replies(R"({"cmd":"install_firmware"})");
	/* Another dash on the port, already on a newer version. */
	rig.backend.status.dash_info->fw_version = "1.5.0";
	rig.backend.status.dash = FormatDashInfo(*rig.backend.status.dash_info);
	rig.http.hold_image = false;
	rig.TickUntil([&] { return !rig.Events("result").empty(); });
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"not_started"});
	TEST_ASSERT_TRUE(Contains(rig.Last("result"), "Firmware 1.5.0 is up to date."));
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("update"));
}

void test_an_install_is_not_sent_to_a_dash_that_has_not_answered(void) {
	Rig rig;
	rig.Connect();
	rig.Check();
	rig.http.hold_image = true;
	rig.Replies(R"({"cmd":"install_firmware"})");
	/* Restarted, on a port whose dash has said nothing yet. */
	rig.backend.status.dash_info.reset();
	rig.backend.status.dash.clear();
	rig.http.hold_image = false;
	rig.TickUntil([&] { return !rig.Events("result").empty(); });
	TEST_ASSERT_TRUE(rig.Outcomes() == Strings{"not_started"});
	TEST_ASSERT_TRUE(Contains(rig.Last("result"), "the dash has not answered yet"));
	TEST_ASSERT_EQUAL_size_t(0, rig.Calls("update"));
}

void test_quitting_waits_for_the_queued_commands(void) {
	Rig rig;
	rig.Replies(R"({"cmd":"start"})");
	rig.backend.queued = true;
	rig.server->OnInput("{\"cmd\":\"send\",\"line\":\"backlight off\"}\n{\"cmd\":\"quit\"}\n");
	TEST_ASSERT_EQUAL_size_t(1, rig.Calls("send "));
	TEST_ASSERT_TRUE(rig.Tick());
	rig.backend.queued = false;
	TEST_ASSERT_FALSE(rig.Tick());
}

void test_a_second_check_asks_again(void) {
	Rig rig;
	rig.Check();
	const size_t once = rig.http.Requests();
	rig.http.hold_manifest = true;
	rig.Replies(R"({"cmd":"check_firmware"})");
	rig.TickUntilPhase("checking");
	rig.Refuses(R"({"cmd":"check_firmware"})", "busy");
	rig.http.hold_manifest = false;
	rig.TickUntil([&] { return rig.http.Requests() == 2 * once && rig.Phase() == "checked"; });
}

void test_check_updates_off_asks_nothing(void) {
	Rig rig(R"({"check_updates":false})");
	rig.Refuses(R"({"cmd":"check_firmware"})", "updates_off");
	rig.Tick();
	TEST_ASSERT_EQUAL_size_t(0, rig.http.Requests());
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_hello_comes_first_then_the_state_and_the_firmware);
	RUN_TEST(test_nothing_starts_on_its_own);
	RUN_TEST(test_start_and_stop);
	RUN_TEST(test_send);
	RUN_TEST(test_settings);
	RUN_TEST(test_a_save_that_fails_keeps_the_change);
	RUN_TEST(test_the_lists);
	RUN_TEST(test_capture);
	RUN_TEST(test_a_bad_line_does_not_stop_the_server);
	RUN_TEST(test_state_is_sent_only_when_it_changes);
	RUN_TEST(test_log_lines_are_sent_once);
	RUN_TEST(test_telemetry_is_at_most_ten_a_second);
	RUN_TEST(test_one_command_downloads_and_installs);
	RUN_TEST(test_a_download_is_kept_and_installed_later);
	RUN_TEST(test_the_firmware_commands_refuse);
	RUN_TEST(test_a_second_image_is_refused_while_an_install_downloads);
	RUN_TEST(test_telemetry_coming_back_during_the_download_stops_the_install);
	RUN_TEST(test_a_failed_download_is_reported);
	RUN_TEST(test_an_install_is_checked_against_the_dash_that_is_there_when_the_download_ends);
	RUN_TEST(test_an_install_is_not_sent_to_a_dash_that_has_not_answered);
	RUN_TEST(test_cancel_during_the_download);
	RUN_TEST(test_cancel_during_the_transfer);
	RUN_TEST(test_a_verdict_does_not_end_the_next_install);
	RUN_TEST(test_closing_stdin_waits_for_the_transfer);
	RUN_TEST(test_closing_stdin_ends_an_idle_server);
	RUN_TEST(test_closing_stdin_drops_a_download);
	RUN_TEST(test_closing_stdin_does_not_wait_for_the_self_test);
	RUN_TEST(test_quitting_waits_for_the_queued_commands);
	RUN_TEST(test_a_second_check_asks_again);
	RUN_TEST(test_check_updates_off_asks_nothing);
	return UNITY_END();
}
