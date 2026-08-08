/**
 * Host tests for the iRacing session-info scanner (iracing_yaml.cpp).
 *
 * The scanner is deliberately free of <windows.h> and of any exporter type so it
 * can be exercised here, on Linux, without the game.
 */

#include <string.h>
#include <unity.h>

#include "iracing_yaml.h"

/* Trimmed-down copy of a real iRacing session info document: the 1-space indent
 * levels, block sequences aligned with their parent key, and the handful of keys
 * the provider actually reads. */
static const char kYaml[] =
    "---\n"
    "WeekendInfo:\n"
    " TrackName: spa gp\n"
    " TrackID: 341\n"
    " TrackLength: 7.00 km\n"
    " TrackDisplayName: Circuit de Spa-Francorchamps\n"
    " TrackDisplayShortName: Spa\n"
    " TrackCity: Stavelot\n"
    " TrackCountry: Belgium\n"
    "SessionInfo:\n"
    " Sessions:\n"
    " - SessionNum: 0\n"
    "   SessionLaps: unlimited\n"
    "   SessionTime: 3600.0000 sec\n"
    "   SessionType: Practice\n"
    "   ResultsPositions:\n"
    " - SessionNum: 1\n"
    "   SessionLaps: 12\n"
    "   SessionType: Open Qualify\n"
    " - SessionNum: 2\n"
    "   SessionLaps: 25\n"
    "   SessionType: Race\n"
    "DriverInfo:\n"
    " DriverCarIdx: 7\n"
    " Drivers:\n"
    " - CarIdx: 0\n"
    "   UserName: Pace Car\n"
    "   CarScreenName: Safety PCar\n"
    "   CarIsPaceCar: 1\n"
    " - CarIdx: 3\n"
    "   UserName: Someone Else\n"
    "   CarScreenName: Porsche 911 GT3 R\n"
    "   CarIsPaceCar: 0\n"
    " - CarIdx: 7\n"
    "   UserName: Emanuel Forlin\n"
    "   AbbrevName: 'Forlin, E'\n"
    "   CarScreenName: Mercedes-AMG GT3 2020\n"
    "   CarIsPaceCar: 0\n"
    "SplitTimeInfo:\n"
    " Sectors:\n"
    " - SectorNum: 0\n"
    "   SectorStartPct: 0.0000\n";

static const size_t kYamlLen = sizeof(kYaml) - 1;

void setUp(void) {}
void tearDown(void) {}

static void test_find_value(void) {
    char buf[64];

    TEST_ASSERT_TRUE(YamlFindValue(kYaml, kYamlLen, "TrackDisplayName", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Circuit de Spa-Francorchamps", buf);

    /* Must match the whole key, not a prefix of a longer one. */
    TEST_ASSERT_TRUE(YamlFindValue(kYaml, kYamlLen, "TrackName", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("spa gp", buf);
}

static void test_missing_key_leaves_output_alone(void) {
    char buf[64] = "untouched";
    TEST_ASSERT_FALSE(YamlFindValue(kYaml, kYamlLen, "NoSuchKey", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("untouched", buf);
}

static void test_truncated_value_stays_terminated(void) {
    char buf[8];
    TEST_ASSERT_TRUE(YamlFindValue(kYaml, kYamlLen, "TrackDisplayName", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Circuit", buf);
    TEST_ASSERT_EQUAL_size_t(7, strlen(buf));
}

static void test_quotes_are_stripped(void) {
    char buf[64];
    TEST_ASSERT_TRUE(YamlFindInListItem(kYaml, kYamlLen, "Drivers", "CarIdx", 7, "AbbrevName", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Forlin, E", buf);
}

static void test_session_lookup_by_number(void) {
    char buf[64];

    /* SessionType appears once per session; picking the right one is the whole
     * point of the list-item lookup. */
    TEST_ASSERT_TRUE(YamlFindInListItem(kYaml, kYamlLen, "Sessions", "SessionNum", 0, "SessionType", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Practice", buf);

    TEST_ASSERT_TRUE(YamlFindInListItem(kYaml, kYamlLen, "Sessions", "SessionNum", 1, "SessionType", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Open Qualify", buf);

    TEST_ASSERT_TRUE(YamlFindInListItem(kYaml, kYamlLen, "Sessions", "SessionNum", 2, "SessionType", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Race", buf);

    TEST_ASSERT_TRUE(YamlFindInListItem(kYaml, kYamlLen, "Sessions", "SessionNum", 2, "SessionLaps", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("25", buf);

    TEST_ASSERT_TRUE(YamlFindInListItem(kYaml, kYamlLen, "Sessions", "SessionNum", 0, "SessionLaps", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("unlimited", buf);
}

static void test_driver_lookup_by_car_index(void) {
    char buf[64];

    TEST_ASSERT_TRUE(
        YamlFindInListItem(kYaml, kYamlLen, "Drivers", "CarIdx", 7, "CarScreenName", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Mercedes-AMG GT3 2020", buf);

    /* Car indices are sparse — item position is not the index. */
    TEST_ASSERT_TRUE(
        YamlFindInListItem(kYaml, kYamlLen, "Drivers", "CarIdx", 3, "CarScreenName", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Porsche 911 GT3 R", buf);

    TEST_ASSERT_FALSE(
        YamlFindInListItem(kYaml, kYamlLen, "Drivers", "CarIdx", 99, "CarScreenName", buf, sizeof(buf)));
}

static void test_list_counting(void) {
    TEST_ASSERT_EQUAL_INT(3, YamlCountListItems(kYaml, kYamlLen, "Drivers"));
    TEST_ASSERT_EQUAL_INT(3, YamlCountListItems(kYaml, kYamlLen, "Sessions"));

    /* The pace car sits in Drivers like any other entry, but it is not a rival. */
    TEST_ASSERT_EQUAL_INT(2, YamlCountListItemsExcluding(kYaml, kYamlLen, "Drivers", "CarIsPaceCar", "1"));
}

static void test_list_ends_at_the_next_section(void) {
    /* Sectors follows Drivers; if the Drivers span leaked past SplitTimeInfo the
     * count would pick up the sector entries too. */
    TEST_ASSERT_EQUAL_INT(1, YamlCountListItems(kYaml, kYamlLen, "Sectors"));
    TEST_ASSERT_EQUAL_INT(0, YamlCountListItems(kYaml, kYamlLen, "TrackName"));
    TEST_ASSERT_EQUAL_INT(0, YamlCountListItems(kYaml, kYamlLen, "NotAList"));
}

static void test_degenerate_input(void) {
    char buf[16];
    TEST_ASSERT_FALSE(YamlFindValue(NULL, 0, "X", buf, sizeof(buf)));
    TEST_ASSERT_FALSE(YamlFindValue("", 0, "X", buf, sizeof(buf)));
    TEST_ASSERT_FALSE(YamlFindValue(kYaml, kYamlLen, "TrackName", buf, 0));
    TEST_ASSERT_EQUAL_INT(0, YamlCountListItems("", 0, "Drivers"));
}

static void test_crlf_line_endings(void) {
    static const char kCrlf[] = "WeekendInfo:\r\n TrackDisplayName: Monza\r\n";
    char buf[32];
    TEST_ASSERT_TRUE(YamlFindValue(kCrlf, sizeof(kCrlf) - 1, "TrackDisplayName", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("Monza", buf);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_find_value);
    RUN_TEST(test_missing_key_leaves_output_alone);
    RUN_TEST(test_truncated_value_stays_terminated);
    RUN_TEST(test_quotes_are_stripped);
    RUN_TEST(test_session_lookup_by_number);
    RUN_TEST(test_driver_lookup_by_car_index);
    RUN_TEST(test_list_counting);
    RUN_TEST(test_list_ends_at_the_next_section);
    RUN_TEST(test_degenerate_input);
    RUN_TEST(test_crlf_line_endings);
    return UNITY_END();
}
