#include <unity.h>

#include "overruns.h"

using timing::OverrunCounter;

namespace {

constexpr uint32_t kPeriodUs = 1000;

}  // namespace

void setUp() {}
void tearDown() {}

void test_normal_cycles_count_nothing() {
    OverrunCounter counter(kPeriodUs);
    for (int i = 0; i < 100; ++i) {
        TEST_ASSERT_EQUAL(0, counter.record(1, 450, true));
    }
    TEST_ASSERT_EQUAL(0, counter.counts().total());
}

// Bench 2026-12-06: first cycle (probe, sensor absent) 1866 us, ran past two ticks; the next
// cycle (identifying) took 2 notifications. Both counts belong to startup.
void test_first_cycle_past_two_ticks_is_startup() {
    OverrunCounter counter(kPeriodUs);
    TEST_ASSERT_EQUAL(1, counter.record(1, 1866, false));
    TEST_ASSERT_EQUAL(1, counter.record(2, 476, false));
    TEST_ASSERT_EQUAL(2, counter.counts().startup);
    TEST_ASSERT_EQUAL(0, counter.counts().operational);
}

void test_long_operational_cycle_is_operational() {
    OverrunCounter counter(kPeriodUs);
    counter.record(1, 450, true);
    TEST_ASSERT_EQUAL(1, counter.record(1, 1200, true));
    TEST_ASSERT_EQUAL(1, counter.counts().operational);
    TEST_ASSERT_EQUAL(0, counter.counts().startup);
}

// The cycle in which identification completes starts identifying: its missed tick seen in
// the first operational cycle is still a startup overrun.
void test_missed_tick_belongs_to_previous_cycle_phase() {
    OverrunCounter counter(kPeriodUs);
    counter.record(1, 2100, false);
    counter.record(2, 400, true);
    TEST_ASSERT_EQUAL(2, counter.counts().startup);
    TEST_ASSERT_EQUAL(0, counter.counts().operational);
}

void test_operational_long_cycle_then_loss() {
    OverrunCounter counter(kPeriodUs);
    counter.record(1, 2100, true);  // operational, ran past two ticks
    counter.record(2, 400, false);  // sensor lost in between: the missed tick is operational
    TEST_ASSERT_EQUAL(2, counter.counts().operational);
    TEST_ASSERT_EQUAL(0, counter.counts().startup);
}

void test_exactly_one_period_is_not_an_overrun() {
    OverrunCounter counter(kPeriodUs);
    TEST_ASSERT_EQUAL(0, counter.record(1, 1000, true));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_normal_cycles_count_nothing);
    RUN_TEST(test_first_cycle_past_two_ticks_is_startup);
    RUN_TEST(test_long_operational_cycle_is_operational);
    RUN_TEST(test_missed_tick_belongs_to_previous_cycle_phase);
    RUN_TEST(test_operational_long_cycle_then_loss);
    RUN_TEST(test_exactly_one_period_is_not_an_overrun);
    return UNITY_END();
}
