/**
 * Host tests for the exporter's stdin console (console_commands.cpp).
 *
 * ParseConsoleLine is pure, so most cases check it directly. The round-trip
 * cases then pack what it parsed with the real BuildSystemCommandPacket and
 * feed the frame to the firmware's telemetry_consumer: what the user types is
 * what the dash dispatches.
 */

#include <string.h>
#include <unity.h>

#include <string>

#include "app/console/console_commands.h"
#include "telemetry_consumer.h"
#include "io/packer/telemetry_packer.h"

void setUp(void) { telemetry_consumer_init(); }
void tearDown(void) {}

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static PendingCommand parse_ok(const char* text) {
    ConsoleLine line = ParseConsoleLine(text);
    TEST_ASSERT_EQUAL_MESSAGE(ConsoleLineKind::kCommand, line.kind, text);
    return line.command;
}

static void assert_error(const char* text) {
    ConsoleLine line = ParseConsoleLine(text);
    TEST_ASSERT_EQUAL_MESSAGE(ConsoleLineKind::kError, line.kind, text);
    TEST_ASSERT_FALSE_MESSAGE(line.error.empty(), text);
}

static std::string args_as_string(const PendingCommand& cmd) { return std::string(cmd.args.begin(), cmd.args.end()); }

/* Pack `cmd` the way the exporter's main loop does and push it through the
 * dash's parser, one byte at a time. */
static telemetry_command_t send_to_dash(const PendingCommand& cmd, uint8_t seq) {
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_TRUE(BuildSystemCommandPacket(cmd.cmd, seq, cmd.args.data(), static_cast<uint8_t>(cmd.args.size()),
                                              buf, &len));
    telemetry_status_t status = TELEM_OK;
    for (size_t i = 0; i < len; i++) {
        status = telemetry_consumer_feed_byte(buf[i]);
    }
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, status);

    telemetry_command_t out;
    memset(&out, 0, sizeof(out));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&out));
    return out;
}

/* ── Blank lines and help ────────────────────────────────────────────────── */

void test_blank_lines_are_empty(void) {
    TEST_ASSERT_EQUAL(ConsoleLineKind::kEmpty, ParseConsoleLine("").kind);
    TEST_ASSERT_EQUAL(ConsoleLineKind::kEmpty, ParseConsoleLine("   \t ").kind);
    TEST_ASSERT_EQUAL(ConsoleLineKind::kEmpty, ParseConsoleLine("\r").kind);
}

void test_help(void) {
    TEST_ASSERT_EQUAL(ConsoleLineKind::kHelp, ParseConsoleLine("help").kind);
    TEST_ASSERT_EQUAL(ConsoleLineKind::kHelp, ParseConsoleLine("HELP").kind);
    TEST_ASSERT_EQUAL(ConsoleLineKind::kHelp, ParseConsoleLine("?").kind);
}

void test_unknown_verb_is_an_error(void) {
    assert_error("skins dark");
    assert_error("switch");
    assert_error("42");
}

/* ── skin ────────────────────────────────────────────────────────────────── */

void test_skin_sends_the_name_bytes(void) {
    PendingCommand cmd = parse_ok("skin dark");
    TEST_ASSERT_EQUAL(SYS_CMD_SET_SKIN, cmd.cmd);
    TEST_ASSERT_EQUAL_STRING("dark", args_as_string(cmd).c_str());
}

/* The verb is case-insensitive; the name is a directory on the SD card, so it
 * goes through exactly as typed, minus surrounding whitespace. */
void test_skin_name_keeps_its_case_and_is_trimmed(void) {
    PendingCommand cmd = parse_ok("  SKIN \t Dark_V2  \r");
    TEST_ASSERT_EQUAL(SYS_CMD_SET_SKIN, cmd.cmd);
    TEST_ASSERT_EQUAL_STRING("Dark_V2", args_as_string(cmd).c_str());
}

void test_skin_without_name_is_an_error(void) {
    assert_error("skin");
    assert_error("skin   ");
}

/* Validity is the dash's call (it logs why); the console only enforces the
 * wire width. So "../etc" is sent, and the dash rejects it (scenario S6). */
void test_skin_name_is_not_validated_beyond_length(void) {
    PendingCommand cmd = parse_ok("skin ../etc");
    TEST_ASSERT_EQUAL_STRING("../etc", args_as_string(cmd).c_str());
}

void test_skin_name_length_limit(void) {
    const std::string max_name(kConsoleSkinNameMax, 'a');
    PendingCommand cmd = parse_ok(("skin " + max_name).c_str());
    TEST_ASSERT_EQUAL_size_t(kConsoleSkinNameMax, cmd.args.size());

    assert_error(("skin " + max_name + "a").c_str());
}

/* ── reload / next / prev ────────────────────────────────────────────────── */

void test_reload_has_no_args(void) {
    PendingCommand cmd = parse_ok("reload");
    TEST_ASSERT_EQUAL(SYS_CMD_RELOAD_SKIN, cmd.cmd);
    TEST_ASSERT_EQUAL_size_t(0, cmd.args.size());
}

void test_next_and_prev_cycle_by_one(void) {
    PendingCommand next = parse_ok("next");
    TEST_ASSERT_EQUAL(SYS_CMD_CYCLE_SCREEN, next.cmd);
    TEST_ASSERT_EQUAL_size_t(1, next.args.size());
    TEST_ASSERT_EQUAL_INT8(1, static_cast<int8_t>(next.args[0]));

    PendingCommand prev = parse_ok("Prev");
    TEST_ASSERT_EQUAL(SYS_CMD_CYCLE_SCREEN, prev.cmd);
    TEST_ASSERT_EQUAL_INT8(-1, static_cast<int8_t>(prev.args[0]));
}

void test_argless_verbs_reject_an_argument(void) {
    assert_error("reload dark");
    assert_error("next 2");
    assert_error("prev x");
}

/* ── page ────────────────────────────────────────────────────────────────── */

void test_page_index(void) {
    PendingCommand zero = parse_ok("page 0");
    TEST_ASSERT_EQUAL(SYS_CMD_SET_SCREEN, zero.cmd);
    TEST_ASSERT_EQUAL_size_t(1, zero.args.size());
    TEST_ASSERT_EQUAL_UINT8(0, zero.args[0]);

    TEST_ASSERT_EQUAL_UINT8(255, parse_ok("page 255").args[0]);
}

void test_page_rejects_bad_indices(void) {
    assert_error("page");
    assert_error("page 256");
    assert_error("page -1");
    assert_error("page +1");
    assert_error("page abc");
    assert_error("page 1x");
    assert_error("page 1 2");
    assert_error("page 99999999999999999999");
    assert_error("screen 1"); /* the old verb is gone */
}

/* ── backlight ───────────────────────────────────────────────────────────── */

void test_backlight_on_off_and_percent(void) {
    PendingCommand on = parse_ok("backlight on");
    TEST_ASSERT_EQUAL(SYS_CMD_SET_BACKLIGHT, on.cmd);
    TEST_ASSERT_EQUAL_size_t(1, on.args.size());
    TEST_ASSERT_EQUAL_UINT8(100, on.args[0]);

    TEST_ASSERT_EQUAL_UINT8(0, parse_ok("Backlight OFF").args[0]);
    TEST_ASSERT_EQUAL_UINT8(0, parse_ok("backlight 0").args[0]);
    TEST_ASSERT_EQUAL_UINT8(40, parse_ok("backlight 40").args[0]);
    TEST_ASSERT_EQUAL_UINT8(100, parse_ok("backlight 100").args[0]);
}

void test_backlight_rejects_bad_values(void) {
    assert_error("backlight");
    assert_error("backlight 101");
    assert_error("backlight -1");
    assert_error("backlight dim");
    assert_error("backlight on off");
}

/* ── overlay ─────────────────────────────────────────────────────────────── */

void test_overlay_modes(void) {
    PendingCommand show = parse_ok("overlay show");
    TEST_ASSERT_EQUAL(SYS_CMD_DEBUG_OVERLAY, show.cmd);
    TEST_ASSERT_EQUAL_size_t(1, show.args.size());
    TEST_ASSERT_EQUAL_UINT8(1, show.args[0]);

    TEST_ASSERT_EQUAL_UINT8(0, parse_ok("overlay hide").args[0]);
    TEST_ASSERT_EQUAL_UINT8(2, parse_ok("OVERLAY Toggle").args[0]);
}

void test_overlay_rejects_bad_modes(void) {
    assert_error("overlay");
    assert_error("overlay on");
    assert_error("overlay 1");
}

/* ── reboot ──────────────────────────────────────────────────────────────── */

void test_reboot_has_no_args(void) {
    PendingCommand cmd = parse_ok("reboot");
    TEST_ASSERT_EQUAL(SYS_CMD_REBOOT, cmd.cmd);
    TEST_ASSERT_EQUAL_size_t(0, cmd.args.size());

    assert_error("reboot now");
}

/* ── Builders ────────────────────────────────────────────────────────────── */

/* The GUI calls the builders directly; they must lay out exactly what the
 * matching console line does. */
void test_builders_match_the_parser(void) {
    const struct {
        PendingCommand built;
        const char* line;
    } cases[] = {
        {MakeSetSkin("dark"), "skin dark"},
        {MakeReloadSkin(), "reload"},
        {MakeSetScreen(3), "page 3"},
        {MakeCycleScreen(1), "next"},
        {MakeCycleScreen(-1), "prev"},
        {MakeSetBacklight(100), "backlight on"},
        {MakeDebugOverlay(OverlayMode::kToggle), "overlay toggle"},
        {MakeReboot(), "reboot"},
    };
    for (const auto& c : cases) {
        PendingCommand parsed = parse_ok(c.line);
        TEST_ASSERT_EQUAL_MESSAGE(parsed.cmd, c.built.cmd, c.line);
        TEST_ASSERT_TRUE_MESSAGE(parsed.args == c.built.args, c.line);
    }
}

/* ── DescribeCommand ─────────────────────────────────────────────────────── */

void test_describe_command(void) {
    TEST_ASSERT_EQUAL_STRING("SET_SKIN dark", DescribeCommand(parse_ok("skin dark")).c_str());
    TEST_ASSERT_EQUAL_STRING("RELOAD_SKIN", DescribeCommand(parse_ok("reload")).c_str());
    TEST_ASSERT_EQUAL_STRING("SET_SCREEN 2", DescribeCommand(parse_ok("page 2")).c_str());
    TEST_ASSERT_EQUAL_STRING("CYCLE_SCREEN +1", DescribeCommand(parse_ok("next")).c_str());
    TEST_ASSERT_EQUAL_STRING("CYCLE_SCREEN -1", DescribeCommand(parse_ok("prev")).c_str());
    TEST_ASSERT_EQUAL_STRING("SET_BACKLIGHT 0%", DescribeCommand(parse_ok("backlight off")).c_str());
    TEST_ASSERT_EQUAL_STRING("DEBUG_OVERLAY show", DescribeCommand(parse_ok("overlay show")).c_str());
    TEST_ASSERT_EQUAL_STRING("REBOOT", DescribeCommand(parse_ok("reboot")).c_str());
}

/* ── Round-trip to the dash's parser ─────────────────────────────────────── */

void test_skin_round_trips(void) {
    telemetry_command_t out = send_to_dash(parse_ok("skin dark"), 9);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SKIN, out.command);
    TEST_ASSERT_EQUAL_UINT8(9, out.seq);
    TEST_ASSERT_EQUAL_UINT8(4, out.arg_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY("dark", out.args, 4);
}

void test_max_length_skin_round_trips(void) {
    const std::string max_name(kConsoleSkinNameMax, 'z');
    telemetry_command_t out = send_to_dash(parse_ok(("skin " + max_name).c_str()), 1);
    TEST_ASSERT_EQUAL_UINT8(kConsoleSkinNameMax, out.arg_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(max_name.data(), out.args, kConsoleSkinNameMax);
}

void test_prev_round_trips_as_negative_delta(void) {
    telemetry_command_t out = send_to_dash(parse_ok("prev"), 3);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_CYCLE_SCREEN, out.command);
    TEST_ASSERT_EQUAL_UINT8(1, out.arg_len);
    TEST_ASSERT_EQUAL_INT8(-1, static_cast<int8_t>(out.args[0]));
}

void test_reload_round_trips(void) {
    telemetry_command_t out = send_to_dash(parse_ok("reload"), 200);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_RELOAD_SKIN, out.command);
    TEST_ASSERT_EQUAL_UINT8(0, out.arg_len);
}

void test_backlight_round_trips(void) {
    telemetry_command_t out = send_to_dash(parse_ok("backlight off"), 17);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_BACKLIGHT, out.command);
    TEST_ASSERT_EQUAL_UINT8(1, out.arg_len);
    TEST_ASSERT_EQUAL_UINT8(0, out.args[0]);
}

void test_overlay_round_trips(void) {
    telemetry_command_t out = send_to_dash(parse_ok("overlay toggle"), 18);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_DEBUG_OVERLAY, out.command);
    TEST_ASSERT_EQUAL_UINT8(1, out.arg_len);
    TEST_ASSERT_EQUAL_UINT8(2, out.args[0]);
}

void test_reboot_round_trips(void) {
    telemetry_command_t out = send_to_dash(parse_ok("reboot"), 19);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_REBOOT, out.command);
    TEST_ASSERT_EQUAL_UINT8(0, out.arg_len);
}

/* #122: the session sends GET_INFO on every port open; it takes no args. */
void test_get_info_round_trips(void) {
    const PendingCommand cmd = MakeGetInfo();
    TEST_ASSERT_EQUAL(SYS_CMD_GET_INFO, cmd.cmd);
    TEST_ASSERT_EQUAL_STRING("GET_INFO", DescribeCommand(cmd).c_str());
    telemetry_command_t out = send_to_dash(cmd, 23);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_GET_INFO, out.command);
    TEST_ASSERT_EQUAL_UINT8(0, out.arg_len);
}

void test_get_cert_round_trips(void) {
    const PendingCommand cmd = MakeGetCert();
    TEST_ASSERT_EQUAL(SYS_CMD_GET_CERT, cmd.cmd);
    TEST_ASSERT_EQUAL_STRING("GET_CERT", DescribeCommand(cmd).c_str());
    telemetry_command_t out = send_to_dash(cmd, 24);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_GET_CERT, out.command);
    TEST_ASSERT_EQUAL_UINT8(0, out.arg_len);
}

/* Scenario S7 from the host side: "skin dark" then "page 1" typed back to
 * back get consecutive seqs and reach the dash in order. */
void test_skin_then_page_arrive_in_order(void) {
    telemetry_command_t first = send_to_dash(parse_ok("skin dark"), 255);
    telemetry_command_t second = send_to_dash(parse_ok("page 1"), 0); /* seq wraps */
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SKIN, first.command);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SCREEN, second.command);
    TEST_ASSERT_EQUAL_UINT8(1, second.args[0]);
}

/* ── update-fw (#125) ────────────────────────────────────────────────────── */

static std::string parse_update_fw(const char* text) {
    ConsoleLine line = ParseConsoleLine(text);
    TEST_ASSERT_EQUAL_MESSAGE(ConsoleLineKind::kUpdateFirmware, line.kind, text);
    TEST_ASSERT_TRUE_MESSAGE(line.error.empty(), text);
    return line.path;
}

void test_update_fw_takes_the_image_path(void) {
    TEST_ASSERT_EQUAL_STRING("fw.bin", parse_update_fw("update-fw fw.bin").c_str());
    TEST_ASSERT_EQUAL_STRING("C:\\fw\\fw.bin", parse_update_fw("  UPDATE-FW \t C:\\fw\\fw.bin \r").c_str());
}

/* The path is the rest of the line: spaces inside it stay, and the quotes Explorer's
 * "Copy as path" puts around it go. */
void test_update_fw_keeps_a_path_with_spaces(void) {
    TEST_ASSERT_EQUAL_STRING("C:\\Users\\Sim Racer\\Downloads\\fw v1.1.bin",
                             parse_update_fw("update-fw C:\\Users\\Sim Racer\\Downloads\\fw v1.1.bin").c_str());
    TEST_ASSERT_EQUAL_STRING("C:\\Users\\Sim Racer\\fw.bin",
                             parse_update_fw("update-fw \"C:\\Users\\Sim Racer\\fw.bin\"").c_str());
    TEST_ASSERT_EQUAL_STRING("./my builds/fw.bin", parse_update_fw("update-fw   ./my builds/fw.bin  ").c_str());
}

void test_update_fw_without_a_path_is_an_error(void) {
    assert_error("update-fw");
    assert_error("update-fw   ");
    assert_error("update-fw \"\"");
    assert_error("update-fw \"  \"");
}

/* Not a command for the dash: nothing to pack or send 3x. */
void test_update_fw_is_not_a_dash_command(void) {
    ConsoleLine line = ParseConsoleLine("update-fw fw.bin");
    TEST_ASSERT_EQUAL(SYS_CMD_NOP, line.command.cmd);
    TEST_ASSERT_EQUAL_size_t(0, line.command.args.size());
    assert_error("updatefw fw.bin");
    assert_error("update fw.bin");
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_blank_lines_are_empty);
    RUN_TEST(test_help);
    RUN_TEST(test_unknown_verb_is_an_error);
    RUN_TEST(test_skin_sends_the_name_bytes);
    RUN_TEST(test_skin_name_keeps_its_case_and_is_trimmed);
    RUN_TEST(test_skin_without_name_is_an_error);
    RUN_TEST(test_skin_name_is_not_validated_beyond_length);
    RUN_TEST(test_skin_name_length_limit);
    RUN_TEST(test_reload_has_no_args);
    RUN_TEST(test_next_and_prev_cycle_by_one);
    RUN_TEST(test_argless_verbs_reject_an_argument);
    RUN_TEST(test_page_index);
    RUN_TEST(test_page_rejects_bad_indices);
    RUN_TEST(test_backlight_on_off_and_percent);
    RUN_TEST(test_backlight_rejects_bad_values);
    RUN_TEST(test_overlay_modes);
    RUN_TEST(test_overlay_rejects_bad_modes);
    RUN_TEST(test_reboot_has_no_args);
    RUN_TEST(test_builders_match_the_parser);
    RUN_TEST(test_describe_command);
    RUN_TEST(test_skin_round_trips);
    RUN_TEST(test_max_length_skin_round_trips);
    RUN_TEST(test_prev_round_trips_as_negative_delta);
    RUN_TEST(test_reload_round_trips);
    RUN_TEST(test_backlight_round_trips);
    RUN_TEST(test_overlay_round_trips);
    RUN_TEST(test_reboot_round_trips);
    RUN_TEST(test_skin_then_page_arrive_in_order);
    RUN_TEST(test_get_info_round_trips);
    RUN_TEST(test_get_cert_round_trips);
    RUN_TEST(test_update_fw_takes_the_image_path);
    RUN_TEST(test_update_fw_keeps_a_path_with_spaces);
    RUN_TEST(test_update_fw_without_a_path_is_an_error);
    RUN_TEST(test_update_fw_is_not_a_dash_command);
    return UNITY_END();
}
