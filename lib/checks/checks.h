// Pass criteria of the debug-build verification checks (serial-interface design S7,
// docs/verification.md). The one place the thresholds live; pure, host-tested.
#pragma once

#include <stdint.h>

namespace checks {

struct Thresholds {
    uint32_t burstMaxUs;        // B3: operational burst max
    uint32_t cycleMaxUs;        // A4: operational cycle max
    uint32_t rateTolerance;     // A1: samples vs window, +/-
    uint32_t lostAfterSamples;  // A7: implausible samples until lost
};

// TIGHT: deliberately wrong, so the checks fail on a correct device.
constexpr Thresholds kNormal{200, 800, 10, 10};
constexpr Thresholds kTight{30, 100, 0, 9};

inline const Thresholds& thresholds(bool isTight) {
    return isTight ? kTight : kNormal;
}

// A3 (not tightened): display at 10 Hz +/- 0.5 Hz, in 0.1 Hz.
constexpr uint32_t kMinRenderDeciHz = 95;
constexpr uint32_t kMaxRenderDeciHz = 105;

// B3: needs at least one operational burst.
bool isB3Pass(uint32_t burstCount, uint32_t burstMaxUs, const Thresholds& t);
// A4: needs at least one operational cycle.
bool isA4Pass(uint32_t cycleCount, uint32_t cycleMaxUs, const Thresholds& t);

// A1: samples in the window = window / 1 ms (rounded) +/- tolerance, no overrun.
uint32_t expectedSamples(uint32_t windowUs);
bool isA1Pass(uint32_t samples, uint32_t windowUs, uint32_t overruns, const Thresholds& t);

// A3: render rate within 9.5-10.5 Hz, no overrun.
uint32_t renderDeciHz(uint32_t renders, uint32_t windowUs);
bool isA3Pass(uint32_t renders, uint32_t windowUs, uint32_t overruns);

// A5: the flood (more commands than the queue holds) increased the drop counter.
bool isA5Pass(uint32_t droppedBefore, uint32_t droppedAfter);

// A7: lost after exactly the expected number of implausible samples, and re-identified
// before the first valid sample.
bool isA7Pass(uint32_t lostAfter, bool isReidentified, const Thresholds& t);

// B6: every SPI write frame was asked for by a gain/channel command (0 = 0 without commands).
bool isB6Pass(uint32_t writeFrames, uint32_t commandWrites);

}  // namespace checks
