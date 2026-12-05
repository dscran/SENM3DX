// Verification counters of the debug build (design D12 "Verification instrumentation").
// The acquisition task updates them and publishes a copy in the snapshot; the UI task
// formats and prints them on serial commands. Plain data plus pure update rules, so the
// rules are host-tested; the firmware uses them only with SENM3DX_DEBUG.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace debug {

// min/mean/max of a duration in microseconds.
struct TimingStat {
    uint32_t count;
    uint32_t minUs;
    uint32_t maxUs;
    uint64_t totalUs;

    void add(uint32_t us) {
        if (count == 0 || us < minUs) {
            minUs = us;
        }
        if (us > maxUs) {
            maxUs = us;
        }
        totalUs += us;
        ++count;
    }

    uint32_t meanUs() const { return count == 0 ? 0 : static_cast<uint32_t>(totalUs / count); }
};

// Lengths of runs of consecutive flagged cycles (here: invalid samples per gain change).
struct GapStat {
    uint32_t count;    // completed runs
    uint32_t last;     // length of the last completed run
    uint32_t max;      // longest completed run
    uint32_t current;  // length of the run in progress

    void add(bool isInGap) {
        if (isInGap) {
            ++current;
            return;
        }
        if (current == 0) {
            return;
        }
        ++count;
        last = current;
        if (current > max) {
            max = current;
        }
        current = 0;
    }
};

// Timings are kept separately for the sensor link states that do this work.
enum class Phase : uint8_t { kIdentifying = 0, kOperational = 1 };
constexpr size_t kNumPhases = 2;

struct PhaseTimings {
    TimingStat burst;       // one burst read frame
    TimingStat eepromRead;  // one single-byte EEPROM read frame
    TimingStat mainTask;    // EASYCAT.MainTask()
    TimingStat cycle;       // whole acquisition cycle
};

// Sample numbers (snapshot sampleCount) of the latest link events, for the loss/recovery
// check. A value that changed since the check started marks an event that happened since.
struct LinkTrace {
    uint32_t injectSample;       // first cycle with implausible-frame injection switched on
    uint32_t lostSample;         // link state became lost
    uint32_t identifyingSample;  // link state became identifying
    uint32_t operationalSample;  // link state became operational
    uint32_t firstValidSample;   // first valid sample after becoming operational
};

struct Counters {
    PhaseTimings timings[kNumPhases];
    uint32_t writeFrames;    // SPI write frames, from the driver's only write path
    uint32_t commandWrites;  // writes the command arbiter asked for (gain/channel commands)
    GapStat gainGap;       // invalid samples per gain change
    uint32_t bootToOpMs;   // first EtherCAT OP after boot; 0 = not reached yet
    LinkTrace link;
};

}  // namespace debug
