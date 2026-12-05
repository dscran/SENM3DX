#include <unity.h>

#include <math.h>

#include "envelope.h"

using conversion::EnvelopeAccumulator;
using conversion::Measurement;

namespace {

Measurement fields(float x, float y, float z) {
    return {{x, y, z}, 20.0f, 0};
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_closes_every_100_cycles() {
    EnvelopeAccumulator acc;
    for (int i = 0; i < 99; ++i) {
        TEST_ASSERT_FALSE(acc.add(fields(0, 0, 0), true));
    }
    TEST_ASSERT_TRUE(acc.add(fields(0, 0, 0), true));
    TEST_ASSERT_EQUAL(1, acc.last().sequence);
    for (int i = 0; i < 100; ++i) {
        acc.add(fields(0, 0, 0), true);
    }
    TEST_ASSERT_EQUAL(2, acc.last().sequence);
}

void test_min_max_including_short_spike() {
    EnvelopeAccumulator acc;
    for (int i = 0; i < 100; ++i) {
        const bool spike = i == 40 || i == 41;  // 2 ms spike
        acc.add(fields(spike ? 15.0f : 1.0f, -2.0f + i * 0.01f, 3.0f), true);
    }
    TEST_ASSERT_EQUAL_FLOAT(1.0f, acc.last().min[0]);
    TEST_ASSERT_EQUAL_FLOAT(15.0f, acc.last().max[0]);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, -2.0f, acc.last().min[1]);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, -1.01f, acc.last().max[1]);
    TEST_ASSERT_FALSE(acc.last().isEmpty[2]);
}

void test_invalid_samples_excluded() {
    EnvelopeAccumulator acc;
    for (int i = 0; i < 100; ++i) {
        const bool valid = i < 50;
        acc.add(fields(valid ? 1.0f : 99.0f, 0, 0), valid);
    }
    TEST_ASSERT_EQUAL_FLOAT(1.0f, acc.last().max[0]);
}

void test_empty_flag() {
    EnvelopeAccumulator acc;
    for (int i = 0; i < 100; ++i) {
        acc.add(fields(1.0f, NAN, 2.0f), i != 7);  // Y disabled (NaN)
    }
    TEST_ASSERT_FALSE(acc.last().isEmpty[0]);
    TEST_ASSERT_TRUE(acc.last().isEmpty[1]);
    TEST_ASSERT_TRUE(isnan(acc.last().min[1]));
    for (int i = 0; i < 100; ++i) {
        acc.add(fields(1.0f, 1.0f, 1.0f), false);  // whole interval invalid
    }
    TEST_ASSERT_TRUE(acc.last().isEmpty[0]);
    TEST_ASSERT_TRUE(acc.last().isEmpty[1]);
    TEST_ASSERT_TRUE(acc.last().isEmpty[2]);
}

void test_intervals_independent() {
    EnvelopeAccumulator acc;
    for (int i = 0; i < 100; ++i) acc.add(fields(50.0f, 0, 0), true);
    for (int i = 0; i < 100; ++i) acc.add(fields(1.0f, 0, 0), true);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, acc.last().max[0]);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_closes_every_100_cycles);
    RUN_TEST(test_min_max_including_short_spike);
    RUN_TEST(test_invalid_samples_excluded);
    RUN_TEST(test_empty_flag);
    RUN_TEST(test_intervals_independent);
    return UNITY_END();
}
