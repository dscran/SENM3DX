#include <unity.h>

#include "debug_stats.h"

void setUp() {}
void tearDown() {}

void test_timing_stat_empty() {
    const debug::TimingStat stat{};
    TEST_ASSERT_EQUAL_UINT32(0, stat.count);
    TEST_ASSERT_EQUAL_UINT32(0, stat.meanUs());
}

void test_timing_stat_min_mean_max() {
    debug::TimingStat stat{};
    stat.add(20);
    stat.add(10);
    stat.add(36);
    TEST_ASSERT_EQUAL_UINT32(3, stat.count);
    TEST_ASSERT_EQUAL_UINT32(10, stat.minUs);
    TEST_ASSERT_EQUAL_UINT32(36, stat.maxUs);
    TEST_ASSERT_EQUAL_UINT32(22, stat.meanUs());
}

void test_timing_stat_first_value_sets_min() {
    debug::TimingStat stat{};
    stat.add(500);
    TEST_ASSERT_EQUAL_UINT32(500, stat.minUs);
    TEST_ASSERT_EQUAL_UINT32(500, stat.maxUs);
}

void test_gap_stat_counts_runs() {
    debug::GapStat gap{};
    const bool cycles[] = {false, true, true, true, false, false, true, true, false};
    for (bool isInGap : cycles) {
        gap.add(isInGap);
    }
    TEST_ASSERT_EQUAL_UINT32(2, gap.count);
    TEST_ASSERT_EQUAL_UINT32(2, gap.last);
    TEST_ASSERT_EQUAL_UINT32(3, gap.max);
    TEST_ASSERT_EQUAL_UINT32(0, gap.current);
}

void test_gap_stat_run_in_progress_not_counted() {
    debug::GapStat gap{};
    gap.add(true);
    gap.add(true);
    TEST_ASSERT_EQUAL_UINT32(0, gap.count);
    TEST_ASSERT_EQUAL_UINT32(2, gap.current);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_timing_stat_empty);
    RUN_TEST(test_timing_stat_min_mean_max);
    RUN_TEST(test_timing_stat_first_value_sets_min);
    RUN_TEST(test_gap_stat_counts_runs);
    RUN_TEST(test_gap_stat_run_in_progress_not_counted);
    return UNITY_END();
}
