/**
 * Host tests for the GUI's log hand-over (gui/log_buffer.cpp): the session
 * writes from its worker thread, the GUI reads what it hasn't seen yet.
 */

#include <unity.h>

#include <set>
#include <thread>
#include <vector>

#include "gui/log_buffer.h"

void setUp(void) {}
void tearDown(void) {}

void test_empty(void) {
    LogBuffer log;
    TEST_ASSERT_EQUAL_UINT64(0, log.LastSeq());
    TEST_ASSERT_EQUAL_size_t(0, log.Since(0).size());
}

void test_since_returns_only_new_lines(void) {
    LogBuffer log;
    log.Add(LogLevel::kInfo, "one");
    log.Add(LogLevel::kError, "two");
    TEST_ASSERT_EQUAL_UINT64(2, log.LastSeq());

    std::vector<LogLine> all = log.Since(0);
    TEST_ASSERT_EQUAL_size_t(2, all.size());
    TEST_ASSERT_EQUAL_STRING("one", all[0].text.c_str());
    TEST_ASSERT_EQUAL_UINT64(1, all[0].seq);
    TEST_ASSERT_TRUE(all[1].level == LogLevel::kError);

    log.Add(LogLevel::kInfo, "three");
    std::vector<LogLine> fresh = log.Since(2);
    TEST_ASSERT_EQUAL_size_t(1, fresh.size());
    TEST_ASSERT_EQUAL_STRING("three", fresh[0].text.c_str());
    TEST_ASSERT_EQUAL_size_t(0, log.Since(3).size());
    TEST_ASSERT_EQUAL_size_t(0, log.Since(99).size());
}

/* The "Screen bindings:" banner is one message of several lines. */
void test_multi_line_message_becomes_lines(void) {
    LogBuffer log;
    log.Add(LogLevel::kInfo, "Screen bindings:\n  key F9 -> CYCLE_SCREEN +1\r\n  key F10 -> CYCLE_SCREEN -1");
    std::vector<LogLine> lines = log.Since(0);
    TEST_ASSERT_EQUAL_size_t(3, lines.size());
    TEST_ASSERT_EQUAL_STRING("Screen bindings:", lines[0].text.c_str());
    TEST_ASSERT_EQUAL_STRING("  key F9 -> CYCLE_SCREEN +1", lines[1].text.c_str());
    TEST_ASSERT_EQUAL_STRING("  key F10 -> CYCLE_SCREEN -1", lines[2].text.c_str());
    TEST_ASSERT_EQUAL_UINT64(3, lines[2].seq);
}

/* Old lines go; seqs keep counting, so a reader that fell behind still gets
 * whatever is left without repeats. */
void test_capacity_drops_the_oldest(void) {
    LogBuffer log(3);
    for (int i = 1; i <= 5; i++) log.Add(LogLevel::kInfo, std::to_string(i));
    TEST_ASSERT_EQUAL_UINT64(5, log.LastSeq());

    std::vector<LogLine> kept = log.Since(0);
    TEST_ASSERT_EQUAL_size_t(3, kept.size());
    TEST_ASSERT_EQUAL_STRING("3", kept[0].text.c_str());
    TEST_ASSERT_EQUAL_UINT64(3, kept[0].seq);

    std::vector<LogLine> after_four = log.Since(4);
    TEST_ASSERT_EQUAL_size_t(1, after_four.size());
    TEST_ASSERT_EQUAL_STRING("5", after_four[0].text.c_str());
}

void test_sink_adds(void) {
    LogBuffer log;
    LogSink sink = log.Sink();
    sink(LogLevel::kError, "Lost serial port");
    TEST_ASSERT_EQUAL_STRING("Lost serial port", log.Since(0).at(0).text.c_str());
}

/* #122: the dash's own log lines are the CLI's; the GUI's pane keeps none. */
void test_dash_lines_are_not_kept(void) {
    LogBuffer log;
    log.Add(LogLevel::kDash, "dash: I (100) MAIN: hello");
    TEST_ASSERT_EQUAL_UINT64(0, log.LastSeq());
    TEST_ASSERT_EQUAL_size_t(0, log.Since(0).size());

    log.Sink()(LogLevel::kInfo, "dash: fw 1.0.0, protocol 1.0");  // the exporter's own line stays
    TEST_ASSERT_EQUAL_size_t(1, log.Since(0).size());
}

/* The worker and the GUI at once: every line lands exactly once. */
void test_concurrent_writers(void) {
    constexpr int kThreads = 4;
    constexpr int kLinesEach = 1000;
    LogBuffer log(kThreads * kLinesEach);

    std::vector<std::thread> writers;
    for (int t = 0; t < kThreads; t++) {
        writers.emplace_back([&log, t] {
            for (int i = 0; i < kLinesEach; i++) log.Add(LogLevel::kInfo, std::to_string(t * kLinesEach + i));
        });
    }
    uint64_t seen = 0;  // a reader running alongside
    while (seen < kThreads * kLinesEach) {
        for (const LogLine& line : log.Since(seen)) {
            TEST_ASSERT_EQUAL_UINT64(seen + 1, line.seq);
            seen = line.seq;
        }
    }
    for (std::thread& writer : writers) writer.join();

    std::set<std::string> texts;
    for (const LogLine& line : log.Since(0)) texts.insert(line.text);
    TEST_ASSERT_EQUAL_size_t(kThreads * kLinesEach, texts.size());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_empty);
    RUN_TEST(test_since_returns_only_new_lines);
    RUN_TEST(test_multi_line_message_becomes_lines);
    RUN_TEST(test_capacity_drops_the_oldest);
    RUN_TEST(test_sink_adds);
    RUN_TEST(test_dash_lines_are_not_kept);
    RUN_TEST(test_concurrent_writers);
    return UNITY_END();
}
