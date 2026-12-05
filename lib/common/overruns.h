// Acquisition cycle overruns, counted per phase (spec: front-panel "Timing diagnostics on
// INFO page"; design D12). Pure, host-tested; updated by the acquisition task once per cycle.
#pragma once

#include <stdint.h>

namespace timing {

struct Overruns {
    uint32_t operational;  // cycles that started with the sensor operational: a fault
    uint32_t startup;      // all other cycles (absent, identifying, lost): data not valid anyway

    uint32_t total() const { return operational + startup; }
};

class OverrunCounter {
public:
    explicit OverrunCounter(uint32_t periodUs) : periodUs_(periodUs) {}

    // After each cycle: `pendingTicks` = timer notifications taken before this cycle,
    // `cycleUs` = its run time, `isOperational` = sensor link state at its start. Missed
    // ticks (pendingTicks > 1) belong to the previous cycle, which ran long. Returns the
    // number of overruns added.
    uint32_t record(uint32_t pendingTicks, uint32_t cycleUs, bool isOperational) {
        const uint32_t missedTicks = pendingTicks > 1 ? pendingTicks - 1 : 0;
        uint32_t added = 0;
        if (missedTicks > 0) {
            phase(wasOperational_) += missedTicks;
            added = missedTicks;
        } else if (cycleUs > periodUs_) {
            phase(isOperational) += 1;
            added = 1;
        }
        wasOperational_ = isOperational;
        return added;
    }

    const Overruns& counts() const { return counts_; }

private:
    uint32_t& phase(bool isOperational) { return isOperational ? counts_.operational : counts_.startup; }

    uint32_t periodUs_;
    Overruns counts_{};
    bool wasOperational_ = false;
};

}  // namespace timing
