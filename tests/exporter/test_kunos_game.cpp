/**
 * Host tests for the Kunos process check (providers/common/kunos_game.h): which
 * of Assetto Corsa and ACC owns Local\acpmf_*, from the running executables'
 * names. ListProcessNames() itself is Windows-only; these feed the list.
 */

#include <unity.h>

#include <string>
#include <vector>

#include "providers/common/kunos_game.h"

void setUp(void) {}
void tearDown(void) {}

static void test_ac1_executables(void) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(KunosGame::kAc1),
                          static_cast<int>(ClassifyKunosProcesses({"explorer.exe", "acs.exe", "steam.exe"})));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(KunosGame::kAc1), static_cast<int>(ClassifyKunosProcesses({"acs_x86.exe"})));
}

static void test_acc_executable(void) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(KunosGame::kAcc),
                          static_cast<int>(ClassifyKunosProcesses({"steam.exe", "AC2-Win64-Shipping.exe"})));
}

/* Windows file names are case-insensitive, and the snapshot spells them as they were launched. */
static void test_case_is_ignored(void) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(KunosGame::kAc1), static_cast<int>(ClassifyKunosProcesses({"ACS.EXE"})));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(KunosGame::kAcc),
                          static_cast<int>(ClassifyKunosProcesses({"ac2-win64-shipping.exe"})));
}

static void test_both_running(void) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(KunosGame::kBoth),
                          static_cast<int>(ClassifyKunosProcesses({"AC2-Win64-Shipping.exe", "acs.exe"})));
}

/* A whole-name match: Content Manager, launchers and lookalikes are not the game. */
static void test_other_executables_are_neither(void) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(KunosGame::kNone), static_cast<int>(ClassifyKunosProcesses({})));
    TEST_ASSERT_EQUAL_INT(
        static_cast<int>(KunosGame::kNone),
        static_cast<int>(ClassifyKunosProcesses({"Content Manager.exe", "AssettoCorsa.exe", "acs", "xacs.exe",
                                                 "acs.exe.bak", "AC2-Win64-Shipping", "AC2.exe", ""})));
}

static void test_names(void) {
    TEST_ASSERT_EQUAL_STRING("Assetto Corsa", KunosGameName(KunosGame::kAc1));
    TEST_ASSERT_EQUAL_STRING("ACC", KunosGameName(KunosGame::kAcc));
    TEST_ASSERT_EQUAL_STRING("", KunosGameName(KunosGame::kNone));
    TEST_ASSERT_EQUAL_STRING("", KunosGameName(KunosGame::kBoth));
}

/* An explicit choice must not read the other title's blocks as its own. */
static void test_other_kunos_game_running(void) {
    struct Case {
        KunosGame chosen;
        KunosGame running;
        KunosGame other;
    };
    const Case cases[] = {
        {KunosGame::kAc1, KunosGame::kAcc, KunosGame::kAcc},   {KunosGame::kAc1, KunosGame::kBoth, KunosGame::kAcc},
        {KunosGame::kAc1, KunosGame::kAc1, KunosGame::kNone},  {KunosGame::kAc1, KunosGame::kNone, KunosGame::kNone},
        {KunosGame::kAcc, KunosGame::kAc1, KunosGame::kAc1},   {KunosGame::kAcc, KunosGame::kBoth, KunosGame::kAc1},
        {KunosGame::kAcc, KunosGame::kAcc, KunosGame::kNone},  {KunosGame::kAcc, KunosGame::kNone, KunosGame::kNone},
        {KunosGame::kNone, KunosGame::kBoth, KunosGame::kNone},
    };
    for (const Case& c : cases) {
        TEST_ASSERT_EQUAL_INT(static_cast<int>(c.other), static_cast<int>(OtherKunosGameRunning(c.chosen, c.running)));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_ac1_executables);
    RUN_TEST(test_acc_executable);
    RUN_TEST(test_case_is_ignored);
    RUN_TEST(test_both_running);
    RUN_TEST(test_other_executables_are_neither);
    RUN_TEST(test_names);
    RUN_TEST(test_other_kunos_game_running);
    return UNITY_END();
}
