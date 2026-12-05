// Averaged measurement for the serial `MEAS? <n>` (spec: serial-interface "Averaged
// measurement"; design S3). The acquisition task only adds integer sums per cycle; the UI
// task computes the statistics from the result.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "conversion.h"
#include "sensor_types.h"

namespace conversion {

constexpr size_t kNumMeasureChannels = senm3dx::kNumAxes + 1;  // X, Y, Z, temperature
constexpr size_t kTemperatureChannel = senm3dx::kNumAxes;

enum class MeasureEnd : uint8_t {
    kRunning,
    kDone,            // all requested samples taken
    kStateChanged,    // gain or channel enable differs from the start
    kSensorLost,      // link left the operational state; n = samples so far
    kNotOperational,  // sensor not operational at the start
    kCancelled,
};

// Coefficients at the gain/enable state of the measurement.
struct MeasureCoefficients {
    float zeroCounts[senm3dx::kNumAxes];
    float mTPerCount[senm3dx::kNumAxes];
    float tempZeroCounts;
    float degCPerCount;
    calblock::Status calStatus;
};

MeasureCoefficients coefficientsFor(const Coefficients& coefficients, const senm3dx::ChannelState& state);

struct MeasureResult {
    MeasureEnd end;
    uint32_t requested;
    uint32_t n;      // samples taken (valid or not)
    uint32_t valid;  // samples in the sums
    int64_t sum[kNumMeasureChannels];          // raw counts of valid samples
    uint64_t sumSquares[kNumMeasureChannels];  // 10000 x 65535^2 < 2^43
    uint32_t overrange[senm3dx::kNumAxes];     // valid samples at a saturation threshold, enabled axes
    senm3dx::ChannelState state;               // at the start
    MeasureCoefficients coefficients;          // set by takeResult()
};

class MeasureAccumulator {
public:
    void start(uint32_t count);
    void cancel();
    bool isRunning() const { return isRunning_; }

    // Once per acquisition cycle with that cycle's sample and the state it was read with.
    // The first call after start() fixes the state the measurement is taken at.
    MeasureEnd add(const senm3dx::RawSample& raw, const senm3dx::ChannelState& sampleState, bool isOperational,
                   bool isValid);

    // The ended measurement, with the coefficients for its state.
    MeasureResult takeResult(const Coefficients& coefficients) const;

private:
    MeasureEnd end(MeasureEnd reason);
    void accumulate(const senm3dx::RawSample& raw);

    MeasureResult result_{};
    bool isRunning_ = false;
    bool hasStarted_ = false;  // first sample seen
};

struct ChannelStats {
    double meanRaw;  // counts
    double stdRaw;   // population standard deviation, counts
    double mean;     // mT or degC; NaN for a disabled axis
    double std;
};

struct MeasureStats {
    ChannelStats channel[kNumMeasureChannels];  // X, Y, Z, temperature
};

// Means and standard deviations of the valid samples; all NaN if none is valid. The
// converted mean is the conversion of the raw mean with the result's coefficients.
MeasureStats statistics(const MeasureResult& result);

}  // namespace conversion
