// Raw counts -> mT / degC (spec: field-conversion).
#pragma once

#include <stdint.h>

#include "calblock.h"
#include "sensor_types.h"

namespace conversion {

// Precomputed per (axis, gain) so a sample costs one subtraction and one multiplication
// per axis (design D4).
struct Coefficients {
    float zeroCounts[senm3dx::kNumAxes][senm3dx::kNumGains];  // 32768 + offset
    float mTPerCount[senm3dx::kNumAxes][senm3dx::kNumGains];  // 1 / effective sensitivity
    float tempZeroCounts;
    float degCPerCount;
    calblock::Status calStatus;
};

// From a parsed calibration block: its values when valid, nominal values otherwise.
Coefficients coefficientsFrom(const calblock::ParseResult& block);

struct Measurement {
    float field[senm3dx::kNumAxes];  // mT; NaN if the axis is disabled or the sample not valid
    float temperature;               // degC; NaN if the sample is not valid
    uint8_t overrangeMask;           // axisBit() per enabled axis at a saturation threshold
};

bool isOverrange(uint16_t raw);

// `isValid` false (sensor absent/lost, gain switch in progress) makes every value NaN.
Measurement convert(const Coefficients& coefficients, const senm3dx::RawSample& raw,
                    const senm3dx::ChannelState& state, bool isValid);

}  // namespace conversion
