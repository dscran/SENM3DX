#include "arbiter.h"

#include "senm3dx_frame.h"

using senm3dx::ChannelState;
using senm3dx::kNumAxes;

namespace arbiter {
namespace {

bool isBusy(uint8_t status) {
    return (status & senm3dx::frame::kStatusBusy) != 0;
}

Outcome notDone() {
    return {false, Source::kPanel, 0, false, Failure::kNone};
}

bool selectsInvalidGain(const Command& command) {
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        const bool isSelected = (command.gainSelect & senm3dx::axisBit(axis)) != 0;
        if (isSelected && !senm3dx::isValidGainCode(command.gain[axis])) {
            return true;
        }
    }
    return false;
}

}  // namespace

Command panelCycleGain(uint8_t axis) {
    Command command{};
    command.source = Source::kPanel;
    command.kind = Kind::kCycleGain;
    command.axis = axis;
    return command;
}

Command plcSet(uint8_t tag, uint8_t gainSelect, const uint8_t (&gain)[kNumAxes], uint8_t enableSelect,
               uint8_t enableMask) {
    Command command{};
    command.source = Source::kPlc;
    command.kind = Kind::kSet;
    command.tag = tag;
    command.gainSelect = gainSelect & senm3dx::kAllAxesMask;
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        command.gain[axis] = gain[axis];
    }
    command.enableSelect = enableSelect & senm3dx::kAllAxesMask;
    command.enableMask = enableMask & senm3dx::kAllAxesMask;
    return command;
}

Command serialGain(uint8_t tag, uint8_t axis, uint8_t gainCode) {
    uint8_t gain[kNumAxes] = {};
    if (axis < kNumAxes) {
        gain[axis] = gainCode;
    }
    Command command = plcSet(tag, axis < kNumAxes ? senm3dx::axisBit(axis) : 0, gain, 0, 0);
    command.source = Source::kSerial;
    return command;
}

Command serialChannelEnable(uint8_t tag, uint8_t enableMask) {
    const uint8_t noGain[kNumAxes] = {};
    Command command = plcSet(tag, 0, noGain, senm3dx::kAllAxesMask, enableMask);
    command.source = Source::kSerial;
    return command;
}

ChannelState nextInGainCycle(const ChannelState& state, uint8_t axis) {
    ChannelState next = state;
    const uint8_t bit = senm3dx::axisBit(axis);
    if (!state.isEnabled(axis)) {
        next.gain[axis] = senm3dx::kG3000;
        next.enableMask = static_cast<uint8_t>(state.enableMask | bit);
    } else if (state.gain[axis] >= senm3dx::kG15) {
        next.enableMask = static_cast<uint8_t>(state.enableMask & ~bit);
    } else {
        next.gain[axis] = static_cast<uint8_t>(state.gain[axis] + 1);
    }
    return next;
}

bool Arbiter::submit(const Command& command) {
    if (isQueueFull()) {
        return false;
    }
    queue_[(head_ + count_) % kQueueCapacity] = command;
    ++count_;
    return true;
}

void Arbiter::adoptState(const ChannelState& state) {
    state_ = state;
    refreshCountdown_ = kRefreshIntervalCycles;
}

CycleResult Arbiter::runCycle(bool isSensorOperational, uint8_t status) {
    CycleResult result{true, state_, notDone()};
    if (phase_ != Phase::kIdle && !isSensorOperational) {
        phase_ = Phase::kIdle;
        result.outcome = finish(Failure::kNotOperational);  // sensor lost while running
        return result;
    }
    if (phase_ == Phase::kIdle) {
        result.outcome = startNext(isSensorOperational);
        if (phase_ == Phase::kIdle && isSensorOperational) {
            refreshIfDue();
        }
        return result;
    }
    result.outcome = advance(status, result.isSampleValid);
    return result;
}

bool Arbiter::pop(Command& command) {
    if (count_ == 0) {
        return false;
    }
    command = queue_[head_];
    head_ = (head_ + 1) % kQueueCapacity;
    --count_;
    return true;
}

// Takes the next command from the queue; rejected or no-op commands finish immediately.
Outcome Arbiter::startNext(bool isSensorOperational) {
    if (!pop(current_)) {
        return notDone();
    }
    hasError_ = false;
    if (!isSensorOperational) {
        return finish(Failure::kNotOperational);
    }
    if (!plan(current_)) {
        return finish(Failure::kInvalid);
    }
    return continueAfterGainStep();
}

// Turns the command into gain steps (in axis order) followed by at most one enable step.
// Returns false if the command is invalid as a whole.
bool Arbiter::plan(const Command& command) {
    numGainSteps_ = 0;
    nextGainStep_ = 0;
    hasEnableStep_ = false;
    if (command.kind == Kind::kSet) {
        if (selectsInvalidGain(command)) {
            return false;
        }
        planSet(command);
        return true;
    }
    if (command.axis >= kNumAxes) {
        return false;
    }
    const ChannelState next = nextInGainCycle(state_, command.axis);
    if (next.gain[command.axis] != state_.gain[command.axis]) {
        gainSteps_[numGainSteps_++] = {command.axis, next.gain[command.axis]};
    }
    hasEnableStep_ = next.enableMask != state_.enableMask;
    targetEnableMask_ = next.enableMask;
    return true;
}

void Arbiter::planSet(const Command& command) {
    for (uint8_t axis = 0; axis < kNumAxes; ++axis) {
        const bool isSelected = (command.gainSelect & senm3dx::axisBit(axis)) != 0;
        if (isSelected && command.gain[axis] != state_.gain[axis]) {
            gainSteps_[numGainSteps_++] = {axis, command.gain[axis]};
        }
    }
    const uint8_t keep = static_cast<uint8_t>(state_.enableMask & ~command.enableSelect);
    targetEnableMask_ = static_cast<uint8_t>(keep | (command.enableMask & command.enableSelect));
    hasEnableStep_ = targetEnableMask_ != state_.enableMask;
}

// Starts the next gain step, or applies the enable step and finishes.
Outcome Arbiter::continueAfterGainStep() {
    if (nextGainStep_ < numGainSteps_) {
        phase_ = Phase::kWaitBusyClear;
        phaseCycles_ = 0;
        return notDone();
    }
    if (hasEnableStep_) {
        state_.enableMask = driver_.setChannelEnable(targetEnableMask_);
#ifdef SENM3DX_DEBUG
        ++commandWrites_;
#endif
        hasError_ = hasError_ || state_.enableMask != targetEnableMask_;
    }
    phase_ = Phase::kIdle;
    return finish(hasError_ ? Failure::kFailed : Failure::kNone);
}

Outcome Arbiter::advance(uint8_t status, bool& isSampleValid) {
    ++phaseCycles_;
    if (phase_ == Phase::kWaitBusyClear) {
        if (!isBusy(status)) {
            return writeNextGain();  // this sample was read before the write: still valid
        }
        if (phaseCycles_ > kBusyTimeoutCycles) {
            phase_ = Phase::kIdle;
            return finish(Failure::kFailed);  // busy stuck: nothing written
        }
        return notDone();
    }

    // kWaitSwitchDone: invalid until the first sample that shows busy clear again.
    busySeen_ = busySeen_ || isBusy(status);
    const bool isSwitchDone = !isBusy(status) && (busySeen_ || phaseCycles_ >= kMinSwitchCycles);
    if (isSwitchDone) {
        ++nextGainStep_;
        return continueAfterGainStep();
    }
    isSampleValid = false;
    if (phaseCycles_ > kBusyTimeoutCycles) {
        phase_ = Phase::kIdle;
        return finish(Failure::kFailed);
    }
    return notDone();
}

Outcome Arbiter::writeNextGain() {
    const GainStep step = gainSteps_[nextGainStep_];
    state_.gain[step.axis] = driver_.setGain(step.axis, step.code);
#ifdef SENM3DX_DEBUG
    ++commandWrites_;
#endif
    hasError_ = hasError_ || state_.gain[step.axis] != step.code;
    phase_ = Phase::kWaitSwitchDone;
    phaseCycles_ = 0;
    busySeen_ = false;
    return notDone();
}

Outcome Arbiter::finish(Failure failure) {
    refreshCountdown_ = kRefreshIntervalCycles;
    return {true, current_.source, current_.tag, failure != Failure::kNone, failure};
}

void Arbiter::refreshIfDue() {
    if (--refreshCountdown_ > 0) {
        return;
    }
    refreshCountdown_ = kRefreshIntervalCycles;
    state_ = driver_.readChannelState();
}

}  // namespace arbiter
