#include "measure.h"

#include <math.h>

using senm3dx::ChannelState;
using senm3dx::kNumAxes;

namespace conversion {
namespace {

bool isSameState(const ChannelState& a, const ChannelState& b) {
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        if (a.gain[axis] != b.gain[axis]) {
            return false;
        }
    }
    return a.enableMask == b.enableMask;
}

uint16_t channelValue(const senm3dx::RawSample& raw, size_t channel) {
    return channel == kTemperatureChannel ? raw.temperature : raw.axis[channel];
}

// Exact: valid * sumSquares - sum^2 fits in uint64 for up to 10000 samples of 16 bits.
double populationStd(uint64_t sum, uint64_t sumSquares, uint32_t valid) {
    const uint64_t scaledVariance = static_cast<uint64_t>(valid) * sumSquares - sum * sum;
    return sqrt(static_cast<double>(scaledVariance)) / valid;
}

ChannelStats channelStats(const MeasureResult& result, size_t channel, float zero, float perCount, bool isEnabled) {
    const double meanRaw = static_cast<double>(result.sum[channel]) / result.valid;
    const double stdRaw = populationStd(static_cast<uint64_t>(result.sum[channel]), result.sumSquares[channel],
                                        result.valid);
    if (!isEnabled) {
        return {meanRaw, stdRaw, NAN, NAN};
    }
    return {meanRaw, stdRaw, (meanRaw - zero) * perCount, stdRaw * fabs(perCount)};
}

}  // namespace

MeasureCoefficients coefficientsFor(const Coefficients& coefficients, const ChannelState& state) {
    MeasureCoefficients selected{};
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        const uint8_t gain = state.gain[axis] & 0x03;
        selected.zeroCounts[axis] = coefficients.zeroCounts[axis][gain];
        selected.mTPerCount[axis] = coefficients.mTPerCount[axis][gain];
    }
    selected.tempZeroCounts = coefficients.tempZeroCounts;
    selected.degCPerCount = coefficients.degCPerCount;
    selected.calStatus = coefficients.calStatus;
    return selected;
}

void MeasureAccumulator::start(uint32_t count) {
    result_ = MeasureResult{};
    result_.end = MeasureEnd::kRunning;
    result_.requested = count;
    isRunning_ = true;
    hasStarted_ = false;
}

void MeasureAccumulator::cancel() {
    if (isRunning_) {
        end(MeasureEnd::kCancelled);
    }
}

MeasureEnd MeasureAccumulator::end(MeasureEnd reason) {
    result_.end = reason;
    isRunning_ = false;
    return reason;
}

MeasureEnd MeasureAccumulator::add(const senm3dx::RawSample& raw, const ChannelState& sampleState,
                                   bool isOperational, bool isValid) {
    if (!isRunning_) {
        return result_.end;
    }
    if (!hasStarted_) {
        if (!isOperational) {
            return end(MeasureEnd::kNotOperational);
        }
        result_.state = sampleState;
        hasStarted_ = true;
    }
    if (!isOperational) {
        return end(MeasureEnd::kSensorLost);
    }
    if (!isSameState(sampleState, result_.state)) {
        return end(MeasureEnd::kStateChanged);
    }
    ++result_.n;
    if (isValid) {
        accumulate(raw);
    }
    return result_.n == result_.requested ? end(MeasureEnd::kDone) : MeasureEnd::kRunning;
}

void MeasureAccumulator::accumulate(const senm3dx::RawSample& raw) {
    ++result_.valid;
    for (size_t channel = 0; channel < kNumMeasureChannels; ++channel) {
        const uint64_t value = channelValue(raw, channel);
        result_.sum[channel] += static_cast<int64_t>(value);
        result_.sumSquares[channel] += value * value;
    }
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        if (result_.state.isEnabled(axis) && isOverrange(raw.axis[axis])) {
            ++result_.overrange[axis];
        }
    }
}

MeasureResult MeasureAccumulator::takeResult(const Coefficients& coefficients) const {
    MeasureResult result = result_;
    result.coefficients = coefficientsFor(coefficients, result.state);
    return result;
}

MeasureStats statistics(const MeasureResult& result) {
    MeasureStats stats{};
    if (result.valid == 0) {
        for (ChannelStats& channel : stats.channel) {
            channel = {NAN, NAN, NAN, NAN};
        }
        return stats;
    }
    const MeasureCoefficients& c = result.coefficients;
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        stats.channel[axis] =
            channelStats(result, axis, c.zeroCounts[axis], c.mTPerCount[axis], result.state.isEnabled(axis));
    }
    stats.channel[kTemperatureChannel] =
        channelStats(result, kTemperatureChannel, c.tempZeroCounts, c.degCPerCount, true);
    return stats;
}

}  // namespace conversion
