#include "envelope.h"

#include <math.h>

using senm3dx::kNumAxes;

namespace conversion {

bool EnvelopeAccumulator::add(const Measurement& measurement, bool isValid) {
    for (size_t axis = 0; axis < kNumAxes && isValid; ++axis) {
        const float value = measurement.field[axis];
        if (isnan(value)) {
            continue;
        }
        if (!hasValue_[axis] || value < min_[axis]) min_[axis] = value;
        if (!hasValue_[axis] || value > max_[axis]) max_[axis] = value;
        hasValue_[axis] = true;
    }
    if (++cycles_ < kCyclesPerEnvelope) {
        return false;
    }
    closed_.sequence += 1;
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        closed_.isEmpty[axis] = !hasValue_[axis];
        closed_.min[axis] = hasValue_[axis] ? min_[axis] : NAN;
        closed_.max[axis] = hasValue_[axis] ? max_[axis] : NAN;
    }
    reset();
    return true;
}

void EnvelopeAccumulator::reset() {
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        min_[axis] = 0.0f;
        max_[axis] = 0.0f;
        hasValue_[axis] = false;
    }
    cycles_ = 0;
}

}  // namespace conversion
