// Min/max envelope of valid samples over fixed intervals of acquisition cycles, for the
// PLOT page (design D8). Filled and closed by the acquisition task; the UI only reads
// closed envelopes, so no memory is written by both tasks.
#pragma once

#include <stdint.h>

#include "conversion.h"
#include "sensor_types.h"

namespace conversion {

struct Envelope {
    uint32_t sequence;  // increments with every closed envelope
    float min[senm3dx::kNumAxes];
    float max[senm3dx::kNumAxes];
    bool isEmpty[senm3dx::kNumAxes];  // no valid sample for this axis in the interval
};

class EnvelopeAccumulator {
public:
    static constexpr uint32_t kCyclesPerEnvelope = 100;  // 100 ms at 1 kHz

    EnvelopeAccumulator() { reset(); }

    // Call once per acquisition cycle. Invalid samples and NaN fields (disabled axes) are
    // excluded. Returns true when this cycle closed an envelope (see last()).
    bool add(const Measurement& measurement, bool isValid);

    const Envelope& last() const { return closed_; }

private:
    void reset();

    float min_[senm3dx::kNumAxes];
    float max_[senm3dx::kNumAxes];
    bool hasValue_[senm3dx::kNumAxes];
    uint32_t cycles_ = 0;
    Envelope closed_{};
};

}  // namespace conversion
