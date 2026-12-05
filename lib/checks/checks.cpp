#include "checks.h"

namespace checks {

bool isB3Pass(uint32_t burstCount, uint32_t burstMaxUs, const Thresholds& t) {
    return burstCount > 0 && burstMaxUs <= t.burstMaxUs;
}

bool isA4Pass(uint32_t cycleCount, uint32_t cycleMaxUs, const Thresholds& t) {
    return cycleCount > 0 && cycleMaxUs <= t.cycleMaxUs;
}

uint32_t expectedSamples(uint32_t windowUs) {
    return (windowUs + 500) / 1000;
}

bool isA1Pass(uint32_t samples, uint32_t windowUs, uint32_t overruns, const Thresholds& t) {
    const uint32_t expected = expectedSamples(windowUs);
    const uint32_t deviation = samples > expected ? samples - expected : expected - samples;
    return deviation <= t.rateTolerance && overruns == 0;
}

uint32_t renderDeciHz(uint32_t renders, uint32_t windowUs) {
    if (windowUs == 0) {
        return 0;
    }
    return static_cast<uint32_t>(static_cast<uint64_t>(renders) * 10000000 / windowUs);
}

bool isA3Pass(uint32_t renders, uint32_t windowUs, uint32_t overruns) {
    const uint32_t deciHz = renderDeciHz(renders, windowUs);
    return overruns == 0 && deciHz >= kMinRenderDeciHz && deciHz <= kMaxRenderDeciHz;
}

bool isA5Pass(uint32_t droppedBefore, uint32_t droppedAfter) {
    return droppedAfter > droppedBefore;
}

bool isA7Pass(uint32_t lostAfter, bool isReidentified, const Thresholds& t) {
    return lostAfter == t.lostAfterSamples && isReidentified;
}

bool isB6Pass(uint32_t writeFrames, uint32_t commandWrites) {
    return writeFrames == commandWrites;
}

}  // namespace checks
