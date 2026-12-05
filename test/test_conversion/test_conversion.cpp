#include <unity.h>

#include <math.h>

#include <string>
#include <vector>

#include "../support/vector_files.h"
#include "calblock.h"
#include "conversion.h"
#include "conversion_constants.h"

using calblock::Status;
using conversion::Coefficients;
using senm3dx::ChannelState;
using senm3dx::kAxisX;
using senm3dx::kAxisY;
using senm3dx::kAxisZ;
using senm3dx::RawSample;

namespace {

constexpr float kTolerance = 1e-4f;
constexpr uint16_t kMid = 32768;

calblock::ParseResult parseFile(const char* name) {
    const std::vector<uint8_t> data =
        vectors::readBinary(std::string("test/vectors/calblock/") + name + ".bin");
    return calblock::parse(data.data(), data.size());
}

calblock::ParseResult blockWith(int16_t offsetX0, int16_t sensX0) {
    calblock::ParseResult result{Status::kValid, {}};
    result.block.offset[senm3dx::kG3000][kAxisX] = offsetX0;
    result.block.sens[senm3dx::kG3000][kAxisX] = sensX0;
    result.block.tempZero = 19902;
    result.block.tempSens = 17261;
    return result;
}

Coefficients nominal() {
    return conversion::coefficientsFrom({Status::kAbsent, {}});
}

ChannelState allEnabledAt(uint8_t gain) {
    return {{gain, gain, gain}, senm3dx::kAllAxesMask};
}

RawSample midScale() {
    return {0, {kMid, kMid, kMid}, 23777};
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- 3.1 coefficient table ---

void test_nominal_when_absent() {
    const Coefficients c = nominal();
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kAbsent), static_cast<int>(c.calStatus));
    const float expectedSens[] = {1000.0f, 550.0f, 60.0f, 6.0f};
    for (size_t axis = 0; axis < 3; ++axis) {
        for (size_t gain = 0; gain < 4; ++gain) {
            TEST_ASSERT_EQUAL_FLOAT(32768.0f, c.zeroCounts[axis][gain]);
            TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.0f / expectedSens[gain], c.mTPerCount[axis][gain]);
        }
    }
    TEST_ASSERT_EQUAL_FLOAT(19913.0f, c.tempZeroCounts);
    TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.0f / 168.0f, c.degCPerCount);
}

void test_nominal_when_corrupt() {
    const Coefficients c = conversion::coefficientsFrom(parseFile("flipped_byte"));
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kCorrupt), static_cast<int>(c.calStatus));
    TEST_ASSERT_EQUAL_FLOAT(32768.0f, c.zeroCounts[kAxisY][senm3dx::kG150]);
    TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.0f / 60.0f, c.mTPerCount[kAxisY][senm3dx::kG150]);
    TEST_ASSERT_EQUAL_FLOAT(19913.0f, c.tempZeroCounts);
}

void test_calibrated_when_valid() {
    // valid.bin: offset[G150][Y] = -121, sens[G150][Y] = 8667, temp 19902 / 17261
    const Coefficients c = conversion::coefficientsFrom(parseFile("valid"));
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kValid), static_cast<int>(c.calStatus));
    TEST_ASSERT_EQUAL_FLOAT(32768.0f - 121.0f, c.zeroCounts[kAxisY][senm3dx::kG150]);
    TEST_ASSERT_FLOAT_WITHIN(1e-7f, 1.0f / (60.0f * 1.08667f), c.mTPerCount[kAxisY][senm3dx::kG150]);
    TEST_ASSERT_EQUAL_FLOAT(19902.0f, c.tempZeroCounts);
    TEST_ASSERT_FLOAT_WITHIN(1e-7f, 1.0f / 172.61f, c.degCPerCount);
}

// --- 3.2 per-sample conversion, spec scenarios ---

void test_calibrated_conversion_1mT() {
    // offset -40, 1083 counts/mT at gain code 0, raw 33811 -> (33811 - 32728) / 1083
    const Coefficients c = conversion::coefficientsFrom(blockWith(-40, 8300));
    RawSample raw = midScale();
    raw.axis[kAxisX] = 33811;
    const conversion::Measurement m = conversion::convert(c, raw, allEnabledAt(senm3dx::kG3000), true);
    TEST_ASSERT_FLOAT_WITHIN(kTolerance, 1.000f, m.field[kAxisX]);
}

void test_block_absent_z_gain15() {
    RawSample raw = midScale();
    raw.axis[kAxisZ] = 32774;
    const conversion::Measurement m = conversion::convert(nominal(), raw, allEnabledAt(senm3dx::kG15), true);
    TEST_ASSERT_FLOAT_WITHIN(kTolerance, 1.0f, m.field[kAxisZ]);
}

void test_nominal_temperature() {
    const conversion::Measurement m = conversion::convert(nominal(), midScale(), allEnabledAt(0), true);
    TEST_ASSERT_FLOAT_WITHIN(kTolerance, 23.0f, m.temperature);
}

void test_uses_gain_of_each_axis() {
    RawSample raw = midScale();
    raw.axis[kAxisX] = kMid + 1000;
    raw.axis[kAxisY] = kMid + 550;
    raw.axis[kAxisZ] = kMid + 60;
    const ChannelState state{{senm3dx::kG3000, senm3dx::kG1500, senm3dx::kG150}, senm3dx::kAllAxesMask};
    const conversion::Measurement m = conversion::convert(nominal(), raw, state, true);
    TEST_ASSERT_FLOAT_WITHIN(kTolerance, 1.0f, m.field[kAxisX]);
    TEST_ASSERT_FLOAT_WITHIN(kTolerance, 1.0f, m.field[kAxisY]);
    TEST_ASSERT_FLOAT_WITHIN(kTolerance, 1.0f, m.field[kAxisZ]);
}

void test_disabled_axis_is_nan() {
    ChannelState state = allEnabledAt(0);
    state.enableMask = senm3dx::axisBit(kAxisX) | senm3dx::axisBit(kAxisZ);
    RawSample raw = midScale();
    raw.axis[kAxisY] = 0;  // disabled channels read as 0
    const conversion::Measurement m = conversion::convert(nominal(), raw, state, true);
    TEST_ASSERT_TRUE(isnan(m.field[kAxisY]));
    TEST_ASSERT_FALSE(isnan(m.field[kAxisX]));
    TEST_ASSERT_FALSE(isnan(m.field[kAxisZ]));
    TEST_ASSERT_EQUAL(0, m.overrangeMask);  // a disabled axis reading 0 is not overrange
}

void test_invalid_sample_all_nan() {
    RawSample raw = midScale();
    raw.axis[kAxisX] = 65535;
    const conversion::Measurement m = conversion::convert(nominal(), raw, allEnabledAt(0), false);
    TEST_ASSERT_TRUE(isnan(m.field[kAxisX]));
    TEST_ASSERT_TRUE(isnan(m.field[kAxisY]));
    TEST_ASSERT_TRUE(isnan(m.field[kAxisZ]));
    TEST_ASSERT_TRUE(isnan(m.temperature));
    TEST_ASSERT_EQUAL(0, m.overrangeMask);
}

void test_saturated_high_is_overrange_and_computed() {
    RawSample raw = midScale();
    raw.axis[kAxisX] = 65535;
    const conversion::Measurement m = conversion::convert(nominal(), raw, allEnabledAt(0), true);
    TEST_ASSERT_EQUAL_HEX8(senm3dx::axisBit(kAxisX), m.overrangeMask);
    TEST_ASSERT_FLOAT_WITHIN(kTolerance, 32.767f, m.field[kAxisX]);
}

void test_midscale_no_overrange() {
    RawSample raw = {0, {32760, 32768, 32790}, 23777};
    const conversion::Measurement m = conversion::convert(nominal(), raw, allEnabledAt(0), true);
    TEST_ASSERT_EQUAL(0, m.overrangeMask);
}

void test_overrange_thresholds() {
    TEST_ASSERT_TRUE(conversion::isOverrange(0x0000));
    TEST_ASSERT_TRUE(conversion::isOverrange(conversion::kOverrangeLow));
    TEST_ASSERT_FALSE(conversion::isOverrange(conversion::kOverrangeLow + 1));
    TEST_ASSERT_FALSE(conversion::isOverrange(conversion::kOverrangeHigh - 1));
    TEST_ASSERT_TRUE(conversion::isOverrange(conversion::kOverrangeHigh));
    TEST_ASSERT_TRUE(conversion::isOverrange(0xFFFF));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_nominal_when_absent);
    RUN_TEST(test_nominal_when_corrupt);
    RUN_TEST(test_calibrated_when_valid);
    RUN_TEST(test_calibrated_conversion_1mT);
    RUN_TEST(test_block_absent_z_gain15);
    RUN_TEST(test_nominal_temperature);
    RUN_TEST(test_uses_gain_of_each_axis);
    RUN_TEST(test_disabled_axis_is_nan);
    RUN_TEST(test_invalid_sample_all_nan);
    RUN_TEST(test_saturated_high_is_overrange_and_computed);
    RUN_TEST(test_midscale_no_overrange);
    RUN_TEST(test_overrange_thresholds);
    return UNITY_END();
}
