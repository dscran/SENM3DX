#include "conversion.h"

#include <math.h>

#include "conversion_constants.h"

using senm3dx::kNumAxes;
using senm3dx::kNumGains;

namespace conversion {
namespace {

Coefficients nominalCoefficients(calblock::Status status) {
    Coefficients coefficients{};
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        for (size_t gain = 0; gain < kNumGains; ++gain) {
            coefficients.zeroCounts[axis][gain] = kAdcMidscale;
            coefficients.mTPerCount[axis][gain] = 1.0f / kNominalSens[gain];
        }
    }
    coefficients.tempZeroCounts = kNominalTempZero;
    coefficients.degCPerCount = 1.0f / kNominalTempSens;
    coefficients.calStatus = status;
    return coefficients;
}

Coefficients calibratedCoefficients(const calblock::Block& block) {
    Coefficients coefficients{};
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        for (size_t gain = 0; gain < kNumGains; ++gain) {
            const float sens = kNominalSens[gain] * (1.0f + block.sens[gain][axis] * kSensUnit);
            coefficients.zeroCounts[axis][gain] = kAdcMidscale + block.offset[gain][axis];
            coefficients.mTPerCount[axis][gain] = 1.0f / sens;
        }
    }
    coefficients.tempZeroCounts = block.tempZero;
    coefficients.degCPerCount = 1.0f / (block.tempSens * kTempSensUnit);
    coefficients.calStatus = calblock::Status::kValid;
    return coefficients;
}

Measurement invalidMeasurement() {
    return {{NAN, NAN, NAN}, NAN, 0};
}

}  // namespace

Coefficients coefficientsFrom(const calblock::ParseResult& block) {
    if (block.status == calblock::Status::kValid) {
        return calibratedCoefficients(block.block);
    }
    return nominalCoefficients(block.status);
}

bool isOverrange(uint16_t raw) {
    return raw <= kOverrangeLow || raw >= kOverrangeHigh;
}

Measurement convert(const Coefficients& coefficients, const senm3dx::RawSample& raw,
                    const senm3dx::ChannelState& state, bool isValid) {
    if (!isValid) {
        return invalidMeasurement();
    }
    Measurement measurement = invalidMeasurement();
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        if (!state.isEnabled(axis)) {
            continue;
        }
        const uint8_t gain = state.gain[axis] & 0x03;
        const float counts = static_cast<float>(raw.axis[axis]) - coefficients.zeroCounts[axis][gain];
        measurement.field[axis] = counts * coefficients.mTPerCount[axis][gain];
        if (isOverrange(raw.axis[axis])) {
            measurement.overrangeMask |= senm3dx::axisBit(axis);
        }
    }
    measurement.temperature =
        (static_cast<float>(raw.temperature) - coefficients.tempZeroCounts) * coefficients.degCPerCount;
    return measurement;
}

}  // namespace conversion
