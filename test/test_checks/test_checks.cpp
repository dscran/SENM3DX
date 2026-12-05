#include <unity.h>

#include "checks.h"

using namespace checks;

void setUp() {}
void tearDown() {}

// Values measured on the bench 2026-12-05 pass normally and fail with TIGHT where tightened.

void test_b3_burst_budget() {
    TEST_ASSERT_TRUE(isB3Pass(1000, 74, kNormal));
    TEST_ASSERT_TRUE(isB3Pass(1000, 200, kNormal));
    TEST_ASSERT_FALSE(isB3Pass(1000, 201, kNormal));
    TEST_ASSERT_FALSE(isB3Pass(1000, 74, kTight));
    TEST_ASSERT_FALSE(isB3Pass(0, 0, kNormal));  // no operational burst yet
}

void test_a4_cycle_budget() {
    TEST_ASSERT_TRUE(isA4Pass(73138, 460, kNormal));
    TEST_ASSERT_TRUE(isA4Pass(1, 800, kNormal));
    TEST_ASSERT_FALSE(isA4Pass(1, 801, kNormal));
    TEST_ASSERT_FALSE(isA4Pass(73138, 460, kTight));
    TEST_ASSERT_FALSE(isA4Pass(0, 0, kNormal));
}

void test_a1_rate() {
    TEST_ASSERT_EQUAL(10000, expectedSamples(10000368));
    TEST_ASSERT_EQUAL(10010, expectedSamples(10009600));
    TEST_ASSERT_TRUE(isA1Pass(10000, 10000368, 0, kNormal));
    TEST_ASSERT_TRUE(isA1Pass(10010, 10000000, 0, kNormal));
    TEST_ASSERT_FALSE(isA1Pass(10011, 10000000, 0, kNormal));
    TEST_ASSERT_FALSE(isA1Pass(9989, 10000000, 0, kNormal));
    TEST_ASSERT_FALSE(isA1Pass(10000, 10000000, 1, kNormal));  // overrun
    TEST_ASSERT_TRUE(isA1Pass(10000, 10000000, 0, kTight));
    TEST_ASSERT_FALSE(isA1Pass(10001, 10000000, 0, kTight));
}

void test_a3_render_rate_not_tightened() {
    TEST_ASSERT_EQUAL(99, renderDeciHz(100, 10050000));
    TEST_ASSERT_TRUE(isA3Pass(100, 10050000, 0));
    TEST_ASSERT_TRUE(isA3Pass(95, 10000000, 0));
    TEST_ASSERT_FALSE(isA3Pass(94, 10000000, 0));
    TEST_ASSERT_FALSE(isA3Pass(106, 10000000, 0));
    TEST_ASSERT_FALSE(isA3Pass(100, 10000000, 1));
    TEST_ASSERT_EQUAL(0, renderDeciHz(10, 0));
}

void test_a5_queue_flood() {
    TEST_ASSERT_TRUE(isA5Pass(0, 12));
    TEST_ASSERT_FALSE(isA5Pass(3, 3));
}

void test_a7_loss_after_ten() {
    TEST_ASSERT_TRUE(isA7Pass(10, true, kNormal));
    TEST_ASSERT_FALSE(isA7Pass(10, false, kNormal));
    TEST_ASSERT_FALSE(isA7Pass(11, true, kNormal));
    TEST_ASSERT_FALSE(isA7Pass(10, true, kTight));
}

void test_b6_only_command_writes() {
    TEST_ASSERT_TRUE(isB6Pass(0, 0));
    TEST_ASSERT_TRUE(isB6Pass(3, 3));  // bench 2026-12-06: three gain changes before the suite
    TEST_ASSERT_FALSE(isB6Pass(1, 0));  // a write no command asked for
    TEST_ASSERT_FALSE(isB6Pass(4, 3));
}

void test_threshold_table() {
    TEST_ASSERT_EQUAL(200, thresholds(false).burstMaxUs);
    TEST_ASSERT_EQUAL(30, thresholds(true).burstMaxUs);
    TEST_ASSERT_EQUAL(800, thresholds(false).cycleMaxUs);
    TEST_ASSERT_EQUAL(100, thresholds(true).cycleMaxUs);
    TEST_ASSERT_EQUAL(10, thresholds(false).rateTolerance);
    TEST_ASSERT_EQUAL(0, thresholds(true).rateTolerance);
    TEST_ASSERT_EQUAL(10, thresholds(false).lostAfterSamples);
    TEST_ASSERT_EQUAL(9, thresholds(true).lostAfterSamples);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_b3_burst_budget);
    RUN_TEST(test_a4_cycle_budget);
    RUN_TEST(test_a1_rate);
    RUN_TEST(test_a3_render_rate_not_tightened);
    RUN_TEST(test_a5_queue_flood);
    RUN_TEST(test_a7_loss_after_ten);
    RUN_TEST(test_b6_only_command_writes);
    RUN_TEST(test_threshold_table);
    return UNITY_END();
}
