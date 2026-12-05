// Command arbitration and gain switching (specs: ethercat-interface "last writer wins",
// sensor-interface gain/busy/mirroring, front-panel; design D2).
//
// Panel, PLC and serial commands share one FIFO and run strictly one after another, so a later
// command always sees the state the earlier one left. Panel commands are relative and are
// resolved only when they start. Everything here runs in the acquisition task, advanced
// once per cycle.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "senm3dx_driver.h"
#include "sensor_types.h"

namespace arbiter {

enum class Source : uint8_t { kPanel, kPlc, kSerial };
enum class Kind : uint8_t { kSet, kCycleGain };

struct Command {
    Source source;
    Kind kind;
    uint8_t tag;          // PLC: CmdCounter; serial: request id; panel: unused
    uint8_t axis;         // kCycleGain
    uint8_t gainSelect;   // kSet: logical axis bits whose gain to apply
    uint8_t gain[senm3dx::kNumAxes];
    uint8_t enableSelect; // kSet: logical axis bits whose enable to apply
    uint8_t enableMask;   // kSet: requested enables (logical bits)
};

Command panelCycleGain(uint8_t axis);
Command plcSet(uint8_t tag, uint8_t gainSelect, const uint8_t (&gain)[senm3dx::kNumAxes],
               uint8_t enableSelect, uint8_t enableMask);
Command serialGain(uint8_t tag, uint8_t axis, uint8_t gainCode);  // GAIN <axis> <code>
Command serialChannelEnable(uint8_t tag, uint8_t enableMask);     // CHEN <mask>

enum class Failure : uint8_t {
    kNone,
    kInvalid,         // rejected as a whole: a selected gain code > 3
    kNotOperational,  // rejected, or aborted because the sensor was lost
    kFailed,          // busy timeout or read-back mismatch; state() holds the read-back
};

struct Outcome {
    bool isDone;     // a command finished (or was rejected) this cycle
    Source source;
    uint8_t tag;
    bool isError;    // failure != kNone
    Failure failure;
};

struct CycleResult {
    bool isSampleValid;  // false inside a gain-switch window
    // State in effect when this cycle's sample was read, i.e. before this cycle's writes.
    // Convert and publish the sample with this, not with state(): in the cycle that writes a
    // new gain, the sample still belongs to the old gain.
    senm3dx::ChannelState sampleState;
    Outcome outcome;
};

// Next step of the panel gain cycle: G3000 -> G1500 -> G150 -> G15 -> OFF -> G3000.
// Returns the resulting state for `axis`.
senm3dx::ChannelState nextInGainCycle(const senm3dx::ChannelState& state, uint8_t axis);

class Arbiter {
public:
    static constexpr size_t kQueueCapacity = 10;
    static constexpr uint32_t kBusyTimeoutCycles = 50;     // 50 ms
    static constexpr uint32_t kMinSwitchCycles = 2;        // when busy is never observed set
    static constexpr uint32_t kRefreshIntervalCycles = 100;  // state mirror, 10 Hz

    explicit Arbiter(senm3dx::Driver& driver) : driver_(driver) {}

    // False if the queue is full (the command is dropped).
    bool submit(const Command& command);
    bool isQueueFull() const { return count_ == kQueueCapacity; }

    // Mirror of the sensor's gain/channel state (read-back values only).
    const senm3dx::ChannelState& state() const { return state_; }

    // Takes over the state read during identification; aborts nothing (call when idle or
    // after the sensor was lost, which already aborted the running command).
    void adoptState(const senm3dx::ChannelState& state);

    // `status` is the STATUS byte of this cycle's burst, read before this call.
    CycleResult runCycle(bool isSensorOperational, uint8_t status);

#ifdef SENM3DX_DEBUG
    // setGain/setChannelEnable calls made for commands, one SPI write frame each. Every
    // write frame the driver counts beyond this was not asked for by a command (check B6).
    uint32_t commandWrites() const { return commandWrites_; }
#endif

private:
    enum class Phase : uint8_t { kIdle, kWaitBusyClear, kWaitSwitchDone };

    struct GainStep {
        uint8_t axis;
        uint8_t code;
    };

    bool pop(Command& command);
    Outcome startNext(bool isSensorOperational);
    bool plan(const Command& command);
    void planSet(const Command& command);
    Outcome advance(uint8_t status, bool& isSampleValid);
    Outcome writeNextGain();
    Outcome continueAfterGainStep();
    Outcome finish(Failure failure);
    void refreshIfDue();

    senm3dx::Driver& driver_;
    senm3dx::ChannelState state_{};

    Command queue_[kQueueCapacity] = {};
    size_t head_ = 0;
    size_t count_ = 0;

    // Running command.
    Phase phase_ = Phase::kIdle;
    Command current_{};
    GainStep gainSteps_[senm3dx::kNumAxes] = {};
    size_t numGainSteps_ = 0;
    size_t nextGainStep_ = 0;
    bool hasEnableStep_ = false;
    uint8_t targetEnableMask_ = 0;
    bool hasError_ = false;
    uint32_t phaseCycles_ = 0;
    bool busySeen_ = false;

    uint32_t refreshCountdown_ = kRefreshIntervalCycles;
#ifdef SENM3DX_DEBUG
    uint32_t commandWrites_ = 0;
#endif
};

}  // namespace arbiter
