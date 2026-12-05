#include <unity.h>

#include <math.h>

#include "measure.h"

using namespace conversion;
using senm3dx::ChannelState;
using senm3dx::RawSample;

namespace {

const ChannelState kAllG3000{{0, 0, 0}, senm3dx::kAllAxesMask};
const Coefficients kNominal = coefficientsFrom({calblock::Status::kAbsent, {}});

MeasureAccumulator accumulator;

RawSample sample(uint16_t x, uint16_t y, uint16_t z, uint16_t t) {
    return {0, {x, y, z}, t};
}

// Adds `count` copies of `raw`; returns the last end value.
MeasureEnd addSamples(int count, const RawSample& raw, const ChannelState& state = kAllG3000, bool valid = true) {
    MeasureEnd end = MeasureEnd::kRunning;
    for (int i = 0; i < count; ++i) {
        end = accumulator.add(raw, state, true, valid);
    }
    return end;
}

}  // namespace

void setUp() {
    accumulator = MeasureAccumulator();
}
void tearDown() {}

void test_constant_input_std_zero() {
    accumulator.start(100);
    TEST_ASSERT_TRUE(addSamples(100, sample(33768, 32768, 31768, 23777)) == MeasureEnd::kDone);
    const MeasureResult result = accumulator.takeResult(kNominal);
    TEST_ASSERT_EQUAL(100, result.n);
    TEST_ASSERT_EQUAL(100, result.valid);
    const MeasureStats stats = statistics(result);
    TEST_ASSERT_EQUAL_DOUBLE(33768.0, stats.channel[0].meanRaw);
    TEST_ASSERT_EQUAL_DOUBLE(0.0, stats.channel[0].stdRaw);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 1.0, stats.channel[0].mean);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, -1.0, stats.channel[2].mean);
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, 23.0, stats.channel[kTemperatureChannel].mean);
    TEST_ASSERT_EQUAL_DOUBLE(0.0, stats.channel[kTemperatureChannel].std);
}

void test_two_value_sequence_exact() {
    accumulator.start(4);
    addSamples(2, sample(32768, 0, 0, 20000));
    addSamples(2, sample(32770, 0, 0, 20000));
    const MeasureStats stats = statistics(accumulator.takeResult(kNominal));
    TEST_ASSERT_EQUAL_DOUBLE(32769.0, stats.channel[0].meanRaw);
    TEST_ASSERT_EQUAL_DOUBLE(1.0, stats.channel[0].stdRaw);  // population std
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.001, stats.channel[0].std);  // 1 count at 1000 counts/mT
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.001, stats.channel[0].mean);
}

void test_invalid_samples_excluded_but_counted() {
    accumulator.start(10);
    addSamples(5, sample(32768, 32768, 32768, 20000));
    addSamples(5, sample(60000, 60000, 60000, 60000), kAllG3000, false);
    const MeasureResult result = accumulator.takeResult(kNominal);
    TEST_ASSERT_EQUAL(10, result.n);
    TEST_ASSERT_EQUAL(5, result.valid);
    TEST_ASSERT_EQUAL_DOUBLE(32768.0, statistics(result).channel[1].meanRaw);
}

void test_three_invalid_of_1000_is_done() {
    accumulator.start(1000);
    addSamples(500, sample(32768, 32768, 32768, 20000));
    addSamples(3, sample(0, 0, 0, 0), kAllG3000, false);
    TEST_ASSERT_TRUE(addSamples(497, sample(32768, 32768, 32768, 20000)) == MeasureEnd::kDone);
    const MeasureResult result = accumulator.takeResult(kNominal);
    TEST_ASSERT_TRUE(result.end == MeasureEnd::kDone);
    TEST_ASSERT_EQUAL(1000, result.n);
    TEST_ASSERT_EQUAL(997, result.valid);
}

void test_no_valid_sample_gives_nan() {
    accumulator.start(5);
    addSamples(5, sample(32768, 32768, 32768, 20000), kAllG3000, false);
    const MeasureResult result = accumulator.takeResult(kNominal);
    TEST_ASSERT_TRUE(result.end == MeasureEnd::kDone);
    const MeasureStats stats = statistics(result);
    for (const ChannelStats& channel : stats.channel) {
        TEST_ASSERT_TRUE(isnan(channel.meanRaw));
        TEST_ASSERT_TRUE(isnan(channel.stdRaw));
        TEST_ASSERT_TRUE(isnan(channel.mean));
        TEST_ASSERT_TRUE(isnan(channel.std));
    }
}

void test_loss_after_400_samples() {
    accumulator.start(1000);
    addSamples(400, sample(32768, 32768, 32768, 20000));
    TEST_ASSERT_TRUE(accumulator.add(sample(0, 0, 0, 0), kAllG3000, false, false) == MeasureEnd::kSensorLost);
    const MeasureResult result = accumulator.takeResult(kNominal);
    TEST_ASSERT_TRUE(result.end == MeasureEnd::kSensorLost);
    TEST_ASSERT_EQUAL(400, result.n);
    TEST_ASSERT_FALSE(accumulator.isRunning());
}

void test_not_operational_at_start() {
    accumulator.start(100);
    TEST_ASSERT_TRUE(accumulator.add(sample(0, 0, 0, 0), kAllG3000, false, false) == MeasureEnd::kNotOperational);
    TEST_ASSERT_EQUAL(0, accumulator.takeResult(kNominal).n);
}

void test_disabled_axis_field_nan_raw_reported() {
    const ChannelState zOff{{0, 0, 0}, 0x03};
    accumulator.start(10);
    addSamples(10, sample(32768, 32768, 0, 23777), zOff);
    const MeasureStats stats = statistics(accumulator.takeResult(kNominal));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, stats.channel[2].meanRaw);
    TEST_ASSERT_TRUE(isnan(stats.channel[2].mean));
    TEST_ASSERT_TRUE(isnan(stats.channel[2].std));
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, 23.0, stats.channel[kTemperatureChannel].mean);
}

void test_mt_mean_equals_conversion_of_raw_mean() {
    calblock::Block block{};
    block.offset[2][senm3dx::kAxisY] = -40;
    block.sens[2][senm3dx::kAxisY] = 8300;  // 60 * 1.083 counts/mT
    block.tempZero = 19902;
    block.tempSens = 17261;
    const Coefficients calibrated = coefficientsFrom({calblock::Status::kValid, block});
    const ChannelState g150{{2, 2, 2}, senm3dx::kAllAxesMask};
    const RawSample raw = sample(30000, 34000, 32768, 24000);
    accumulator.start(50);
    addSamples(50, raw, g150);
    const MeasureResult result = accumulator.takeResult(calibrated);
    const MeasureStats stats = statistics(result);
    const Measurement converted = convert(calibrated, raw, g150, true);
    for (size_t axis = 0; axis < senm3dx::kNumAxes; ++axis) {
        TEST_ASSERT_DOUBLE_WITHIN(1e-4, converted.field[axis], stats.channel[axis].mean);
    }
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, converted.temperature, stats.channel[kTemperatureChannel].mean);
    TEST_ASSERT_TRUE(result.coefficients.calStatus == calblock::Status::kValid);
}

void test_gain_change_ends_with_state_changed() {
    accumulator.start(100);
    addSamples(10, sample(32768, 32768, 32768, 20000));
    const ChannelState changed{{0, 3, 0}, senm3dx::kAllAxesMask};
    TEST_ASSERT_TRUE(accumulator.add(sample(32768, 32768, 32768, 20000), changed, true, true) ==
                     MeasureEnd::kStateChanged);
    TEST_ASSERT_FALSE(accumulator.isRunning());
}

void test_channel_enable_change_ends_with_state_changed() {
    accumulator.start(100);
    addSamples(10, sample(32768, 32768, 32768, 20000));
    const ChannelState yOff{{0, 0, 0}, 0x05};
    TEST_ASSERT_TRUE(accumulator.add(sample(32768, 0, 32768, 20000), yOff, true, false) ==
                     MeasureEnd::kStateChanged);
}

void test_10000_samples_at_full_scale_without_overflow() {
    accumulator.start(10000);
    TEST_ASSERT_TRUE(addSamples(10000, sample(65535, 65535, 65535, 65535)) == MeasureEnd::kDone);
    const MeasureResult result = accumulator.takeResult(kNominal);
    const MeasureStats stats = statistics(result);
    TEST_ASSERT_EQUAL_DOUBLE(65535.0, stats.channel[0].meanRaw);
    TEST_ASSERT_EQUAL_DOUBLE(0.0, stats.channel[0].stdRaw);
    TEST_ASSERT_EQUAL(10000, result.overrange[0]);
}

void test_overrange_counted_and_included() {
    accumulator.start(1000);
    addSamples(10, sample(65535, 32768, 32768, 20000));
    addSamples(990, sample(32768, 32768, 32768, 20000));
    const MeasureResult result = accumulator.takeResult(kNominal);
    TEST_ASSERT_EQUAL(10, result.overrange[0]);
    TEST_ASSERT_EQUAL(0, result.overrange[1]);
    const double expectedMean = (10.0 * 65535 + 990.0 * 32768) / 1000;
    TEST_ASSERT_EQUAL_DOUBLE(expectedMean, statistics(result).channel[0].meanRaw);
}

void test_cancel_stops() {
    accumulator.start(100);
    addSamples(10, sample(32768, 32768, 32768, 20000));
    accumulator.cancel();
    TEST_ASSERT_FALSE(accumulator.isRunning());
    TEST_ASSERT_TRUE(accumulator.add(sample(0, 0, 0, 0), kAllG3000, true, true) == MeasureEnd::kCancelled);
    TEST_ASSERT_EQUAL(10, accumulator.takeResult(kNominal).n);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_constant_input_std_zero);
    RUN_TEST(test_two_value_sequence_exact);
    RUN_TEST(test_invalid_samples_excluded_but_counted);
    RUN_TEST(test_three_invalid_of_1000_is_done);
    RUN_TEST(test_no_valid_sample_gives_nan);
    RUN_TEST(test_loss_after_400_samples);
    RUN_TEST(test_not_operational_at_start);
    RUN_TEST(test_disabled_axis_field_nan_raw_reported);
    RUN_TEST(test_mt_mean_equals_conversion_of_raw_mean);
    RUN_TEST(test_gain_change_ends_with_state_changed);
    RUN_TEST(test_channel_enable_change_ends_with_state_changed);
    RUN_TEST(test_10000_samples_at_full_scale_without_overflow);
    RUN_TEST(test_overrange_counted_and_included);
    RUN_TEST(test_cancel_stops);
    return UNITY_END();
}
