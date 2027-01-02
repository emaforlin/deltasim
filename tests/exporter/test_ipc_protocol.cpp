// The messages of --ipc (#230): what each input line is read as, how lines are cut
// out of the input, and the exact text of every line written.

#include <unity.h>

#include <cmath>
#include <cstring>

#include <string>
#include <variant>
#include <vector>

#include "ipc_protocol.h"
#include "telemetry_protocol.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

IpcCommand Command(const std::string &line) {
	const std::variant<IpcCommand, IpcError> parsed = ParseIpcCommand(line);
	TEST_ASSERT_TRUE_MESSAGE(std::holds_alternative<IpcCommand>(parsed), line.c_str());
	return std::get<IpcCommand>(parsed);
}

void Refused(const std::string &line, const char *code, const char *cmd, int id) {
	const std::variant<IpcCommand, IpcError> parsed = ParseIpcCommand(line);
	TEST_ASSERT_TRUE_MESSAGE(std::holds_alternative<IpcError>(parsed), line.c_str());
	const IpcError &error = std::get<IpcError>(parsed);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(code, error.code.c_str(), line.c_str());
	TEST_ASSERT_EQUAL_STRING_MESSAGE(cmd, error.cmd.c_str(), line.c_str());
	TEST_ASSERT_EQUAL_INT_MESSAGE(id, error.id.value_or(-1), line.c_str());
	TEST_ASSERT_FALSE_MESSAGE(error.message.empty(), line.c_str());
}

void Is(const char *expected, const std::string &line) { TEST_ASSERT_EQUAL_STRING(expected, line.c_str()); }

std::vector<std::string> Texts(const std::vector<IpcLineReader::Line> &lines) {
	std::vector<std::string> texts;
	for (const IpcLineReader::Line &line : lines)
		texts.push_back(line.too_long ? "<too long>" : line.text);
	return texts;
}

IpcCommand Named(const char *name, int id) {
	IpcCommand command;
	command.name = name;
	command.id = id;
	return command;
}

} // namespace

void test_each_command_parses(void) {
	using Kind = IpcCommand::Kind;
	const struct {
		const char *name;
		const char *members;
		Kind kind;
	} cases[] = {
		{"start", "", Kind::kStart},
		{"stop", "", Kind::kStop},
		{"send", R"(,"line":"next")", Kind::kSend},
		{"get_settings", "", Kind::kGetSettings},
		{"set_settings", R"(,"settings":{})", Kind::kSetSettings},
		{"list_ports", "", Kind::kListPorts},
		{"list_joysticks", "", Kind::kListJoysticks},
		{"capture", R"(,"target":"key")", Kind::kCapture},
		{"cancel_capture", "", Kind::kCancelCapture},
		{"check_firmware", "", Kind::kCheckFirmware},
		{"download_firmware", "", Kind::kDownloadFirmware},
		{"install_firmware", "", Kind::kInstallFirmware},
		{"cancel", "", Kind::kCancel},
		{"quit", "", Kind::kQuit},
	};
	for (const auto &c : cases) {
		const std::string start = std::string("{\"cmd\":\"") + c.name + "\"" + c.members;
		const IpcCommand without = Command(start + "}");
		TEST_ASSERT_EQUAL_INT(static_cast<int>(c.kind), static_cast<int>(without.kind));
		TEST_ASSERT_EQUAL_STRING(c.name, without.name.c_str());
		TEST_ASSERT_FALSE(without.id.has_value());
		TEST_ASSERT_EQUAL_INT(7, Command(start + R"(,"id":7,"unknown":[1]})").id.value_or(-1));
	}
	TEST_ASSERT_EQUAL_INT(2147483647, Command(R"({"cmd":"stop","id":2147483647})").id.value_or(-1));
}

void test_the_members_are_read(void) {
	TEST_ASSERT_EQUAL_STRING("skin gt3", Command(R"({"cmd":"send","line":"skin gt3"})").line.c_str());
	TEST_ASSERT_EQUAL_STRING(R"({"port":"COM5"})",
							 Command(R"({"cmd":"set_settings","settings":{ "port" : "COM5" }})").settings.c_str());
	TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureTarget::kButton),
						  static_cast<int>(Command(R"({"cmd":"capture","target":"button"})").target));
}

void test_a_member_missing_or_of_the_wrong_type(void) {
	Refused(R"({"cmd":"send","id":1})", "bad_command", "send", 1);
	Refused(R"({"cmd":"send","id":1,"line":3})", "bad_command", "send", 1);
	Refused(R"({"cmd":"set_settings"})", "bad_command", "set_settings", -1);
	Refused(R"({"cmd":"set_settings","settings":[]})", "bad_command", "set_settings", -1);
	Refused(R"({"cmd":"capture"})", "bad_command", "capture", -1);
	Refused(R"({"cmd":"capture","target":"wheel"})", "bad_command", "capture", -1);
	Refused(R"({"cmd":"capture","target":1})", "bad_command", "capture", -1);
	Refused(R"({"cmd":3,"id":2})", "bad_command", "", 2);
	Refused("{}", "bad_command", "", -1);
}

void test_a_bad_id(void) {
	Refused(R"({"cmd":"stop","id":-1})", "bad_command", "stop", -1);
	Refused(R"({"cmd":"stop","id":1.5})", "bad_command", "stop", -1);
	Refused(R"({"cmd":"stop","id":"x"})", "bad_command", "stop", -1);
	Refused(R"({"cmd":"stop","id":2147483648})", "bad_command", "stop", -1);
}

void test_what_is_not_a_command(void) {
	Refused("not json", "bad_json", "", -1);
	Refused("[]", "bad_json", "", -1);
	Refused(R"({"cmd":"stop"} x)", "bad_json", "", -1);
	Refused(std::string("{\"cmd\":\"stop\"}\0x", 16), "bad_json", "", -1);
	Refused(R"({"cmd":"fly","id":4})", "unknown_command", "fly", 4);
}

void test_the_reader_cuts_lines(void) {
	IpcLineReader reader;
	TEST_ASSERT_TRUE(reader.Feed("ab").empty());
	TEST_ASSERT_TRUE(reader.Feed("c\r").empty());
	TEST_ASSERT_TRUE(Texts(reader.Feed("\n")) == std::vector<std::string>{"abc"});
	TEST_ASSERT_TRUE(Texts(reader.Feed("one\ntwo\r\n\n  \r\nthr")) == (std::vector<std::string>{"one", "two"}));
	const std::optional<IpcLineReader::Line> last = reader.Finish();
	TEST_ASSERT_TRUE(last.has_value());
	TEST_ASSERT_EQUAL_STRING("thr", last->text.c_str());
	TEST_ASSERT_FALSE(reader.Finish().has_value());
}

void test_the_reader_limits_a_line(void) {
	IpcLineReader reader;
	const std::string longest(kIpcMaxLine, 'x');
	TEST_ASSERT_TRUE(Texts(reader.Feed(longest + "\r\n")) == std::vector<std::string>{longest});

	/* Answered as soon as it is too long, once; the next line is read. */
	TEST_ASSERT_TRUE(Texts(reader.Feed(longest + "y")) == std::vector<std::string>{"<too long>"});
	TEST_ASSERT_TRUE(reader.Feed("yyy").empty());
	TEST_ASSERT_TRUE(Texts(reader.Feed("yy\nnext\n")) == std::vector<std::string>{"next"});

	TEST_ASSERT_TRUE(Texts(reader.Feed(longest + "y")) == std::vector<std::string>{"<too long>"});
	TEST_ASSERT_FALSE(reader.Finish().has_value());
}

void test_the_answers(void) {
	Is(R"({"event":"hello","protocol":1,"dash_protocol":"1.1"})", HelloLine());
	Is(R"({"event":"reply","cmd":"start","id":7})", ReplyLine(Named("start", 7)));
	IpcCommand anonymous = Named("stop", 0);
	anonymous.id.reset();
	Is(R"({"event":"reply","cmd":"stop"})", ReplyLine(anonymous));
	Is(R"({"event":"error","cmd":"start","id":7,"code":"start_failed","message":"no port"})",
	   ErrorLine({"start", 7, "start_failed", "no port"}));
	Is(R"({"event":"error","code":"bad_json","message":"m"})", ErrorLine({"", std::nullopt, "bad_json", "m"}));
	Is(R"x({"event":"reply","cmd":"list_ports","id":1,"ports":[{"port":"COM5","description":"CH340 (COM5)"}]})x",
	   PortsReplyLine(Named("list_ports", 1), {{"COM5", "CH340 (COM5)"}}));
	Is(R"({"event":"reply","cmd":"list_joysticks","id":2,"joysticks":[{"id":0,"name":"Wheel"}]})",
	   JoysticksReplyLine(Named("list_joysticks", 2), {{0, "Wheel"}}));
}

void test_the_settings_are_one_line(void) {
	SavedConfig config;
	config.exporter.port = "COM5";
	const std::string members =
		R"("settings":{"version":1,"port":"COM5","game":"auto","record_path":"","bindings":{"key_next":"",)"
		R"("key_prev":"","button_next":0,"button_prev":0,"joystick":-1},"recent_skins":[],"car_skins":{},)"
		R"("record_enabled":false,"autostart_streaming":false,"check_updates":true,)"
		R"("window":{"width":760,"height":640}}})";
	Is((R"({"event":"settings",)" + members).c_str(), SettingsLine(config));
	Is((R"({"event":"reply","cmd":"get_settings","id":3,)" + members).c_str(),
	   SettingsReplyLine(Named("get_settings", 3), config));
}

void test_the_state(void) {
	SessionStatus status;
	Is(R"({"event":"state","running":false,"serial":"off","port":null,"game":null,"live":false,)"
	   R"("recording":false,"dash":null})",
	   StateLine(status));

	status.running = true;
	status.serial = SerialState::kOpen;
	status.port = "\\\\.\\COM5";
	status.game = "iRacing";
	status.telemetry_live = true;
	status.recording = true;
	DashDeviceInfo info;
	info.fw_version = "0.1.0";
	info.proto_major = 1;
	info.proto_minor = 1;
	status.dash_info = info;
	status.dash = FormatDashInfo(info);
	Is(R"({"event":"state","running":true,"serial":"open","port":"COM5","game":"iRacing","live":true,)"
	   R"("recording":true,"dash":{"fw":"0.1.0","protocol":"1.1"}})",
	   StateLine(status));

	status.serial = SerialState::kLost;
	status.dash = kDashUnknownText;
	status.dash_info.reset();
	TEST_ASSERT_TRUE(StateLine(status).find(R"("serial":"lost")") != std::string::npos);
	TEST_ASSERT_TRUE(StateLine(status).find(R"("dash":{"fw":null,"protocol":null})") != std::string::npos);

	/* Port "auto" with no dash held (#229): no port, nothing known of a dash. */
	status.serial = SerialState::kSearching;
	status.port.clear();
	status.dash.clear();
	status.telemetry_live = false;
	status.recording = false;
	Is(R"({"event":"state","running":true,"serial":"searching","port":null,"game":"iRacing","live":false,)"
	   R"("recording":false,"dash":null})",
	   StateLine(status));
}

void test_the_telemetry(void) {
	NormalizedTelemetry t{};
	std::memset(t.track_name, 'm', sizeof(t.track_name)); /* no terminator */
	std::strcpy(t.car_model, "GT3");
	std::strcpy(t.car_id, "33");
	t.gear = -1;
	t.rpm = 7000;
	t.speed = 123.44f;
	t.fuel_remaining = 45.25f;
	t.current_lap = 3;
	t.total_laps = 20;
	t.position = 2;
	t.total_cars = 24;
	t.current_lap_time_ms = 61000;
	t.last_lap_time_ms = 92000;
	t.best_lap_time_ms = 91000;
	t.water_temp = 88.0f;
	Is(R"({"event":"telemetry","fps":60,"track":"mmmmmmmmmmmmmmmmmmmmmmmm","car":"GT3","car_id":"33",)"
	   R"("gear":-1,"rpm":7000,"speed":123.4,"fuel":45.3,"lap":3,"total_laps":20,"position":2,"total_cars":24,)"
	   R"("lap_time_ms":61000,"last_lap_time_ms":92000,"best_lap_time_ms":91000,"water_temp":88})",
	   TelemetryLine(t, 59.6));

	NormalizedTelemetry none{};
	none.speed = TELEM_FLOAT_NONE;
	none.fuel_remaining = TELEM_FLOAT_NONE;
	none.water_temp = INFINITY;
	none.last_lap_time_ms = -1;
	none.best_lap_time_ms = static_cast<int>(TELEM_TIME_MAX_MS) + 1;
	Is(R"({"event":"telemetry","fps":0,"track":null,"car":null,"car_id":null,"gear":0,"rpm":0,"speed":null,)"
	   R"("fuel":null,"lap":0,"total_laps":null,"position":null,"total_cars":0,"lap_time_ms":null,)"
	   R"("last_lap_time_ms":null,"best_lap_time_ms":null,"water_temp":null})",
	   TelemetryLine(none, 0.0));
}

void test_the_events(void) {
	Is(R"({"event":"log","level":"info","text":"a"})", LogEventLine({1, LogLevel::kInfo, {}, "a"}));
	/* A newline and a quote are escaped, and a byte that is not UTF-8 is replaced. */
	Is("{\"event\":\"log\",\"level\":\"error\",\"text\":\"a\\nb\\\"c\xEF\xBF\xBD\"}",
	   LogEventLine({2, LogLevel::kError, {}, "a\nb\"c\xE3"}));

	Is(R"({"event":"captured","target":"key","key":"F9"})", CapturedLine(CaptureTarget::kKey, 0x78));
	Is(R"({"event":"captured","target":"button","button":4,"joystick":1})",
	   CapturedLine(CaptureTarget::kButton, CapturedButton{1, 4}));
	Is(R"({"event":"captured","target":"button","cancelled":true})", CapturedLine(CaptureTarget::kButton, {}));

	Is(R"({"event":"firmware","phase":"unchecked","offer":null,"error":null})",
	   FirmwareLine("unchecked", std::nullopt, ""));
	Is(R"({"event":"firmware","phase":"checked","offer":{"version":"1.4.0","action":"update","message":"m"},)"
	   R"("error":"e"})",
	   FirmwareLine("checked", IpcFirmwareOffer{"1.4.0", "update", "m"}, "e"));
	Is(R"({"event":"progress","acked":4096,"total":8192})", ProgressLine(4096, 8192));

	FirmwareReport report;
	report.version = "1.4.0";
	report.message = "m";
	report.may_be_installed = true;
	const std::pair<FirmwareReport::Outcome, const char *> outcomes[] = {
		{FirmwareReport::Outcome::kNotStarted, "not_started"}, {FirmwareReport::Outcome::kFailed, "failed"},
		{FirmwareReport::Outcome::kCancelled, "cancelled"},    {FirmwareReport::Outcome::kAccepted, "accepted"},
		{FirmwareReport::Outcome::kInstalled, "installed"},    {FirmwareReport::Outcome::kNotInstalled, "not_installed"},
	};
	for (const auto &[outcome, name] : outcomes) {
		report.outcome = outcome;
		const std::string expected = std::string(R"({"event":"result","outcome":")") + name +
									 R"(","version":"1.4.0","message":"m","may_be_installed":true})";
		Is(expected.c_str(), ResultLine(report));
	}
}

void test_utf8(void) {
	Is("a\xC3\xB1\xE3\x81\x82\xF0\x9F\x8F\x81", ToValidUtf8("a\xC3\xB1\xE3\x81\x82\xF0\x9F\x8F\x81"));
	const std::string bad = "\xEF\xBF\xBD";
	Is(bad.c_str(), ToValidUtf8("\xE3"));
	Is((bad + bad).c_str(), ToValidUtf8("\xC0\xAF"));               /* overlong */
	Is((bad + bad).c_str(), ToValidUtf8("\xC1\x81"));               /* overlong */
	Is((bad + bad + bad).c_str(), ToValidUtf8("\xE0\x80\x80"));     /* overlong */
	Is((bad + bad + bad + bad).c_str(), ToValidUtf8("\xF0\x80\x80\x80")); /* overlong */
	Is((bad + bad + bad).c_str(), ToValidUtf8("\xED\xA0\x80"));     /* surrogate */
	Is((bad + bad + bad + bad).c_str(), ToValidUtf8("\xF4\x90\x80\x80")); /* over U+10FFFF */
	Is((bad + "a").c_str(), ToValidUtf8("\x80" "a"));               /* a stray continuation */
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_each_command_parses);
	RUN_TEST(test_the_members_are_read);
	RUN_TEST(test_a_member_missing_or_of_the_wrong_type);
	RUN_TEST(test_a_bad_id);
	RUN_TEST(test_what_is_not_a_command);
	RUN_TEST(test_the_reader_cuts_lines);
	RUN_TEST(test_the_reader_limits_a_line);
	RUN_TEST(test_the_answers);
	RUN_TEST(test_the_settings_are_one_line);
	RUN_TEST(test_the_state);
	RUN_TEST(test_the_telemetry);
	RUN_TEST(test_the_events);
	RUN_TEST(test_utf8);
	return UNITY_END();
}
