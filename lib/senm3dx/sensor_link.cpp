#include "sensor_link.h"

#include "senm3dx_frame.h"

namespace senm3dx {
namespace {

constexpr uint8_t kConfigRegisters[] = {frame::kRegChannelCtrl, frame::kRegGainCtrl[kAxisX],
                                        frame::kRegGainCtrl[kAxisY], frame::kRegGainCtrl[kAxisZ]};
constexpr size_t kNumConfigRegisters = sizeof(kConfigRegisters);

bool isAsicEepromInvalid(uint8_t status) {
    return (status & (frame::kStatusEepromChecksumError | frame::kStatusEepromKeyInvalid)) != 0;
}

}  // namespace

LinkCycle SensorLink::runCycle() {
    switch (state_) {
        case LinkState::kIdentifying: return runIdentifying();
        case LinkState::kOperational: return runOperational();
        case LinkState::kAbsent:
        case LinkState::kLost: break;
    }
    return runAbsentOrLost();
}

bool SensorLink::takeBecameOperational() {
    const bool became = becameOperational_;
    becameOperational_ = false;
    return became;
}

bool SensorLink::probe() {
    RawSample sample{};
    if (!driver_.readBurst(sample)) {
        lastFailure_ = LinkFailure::kProbeImplausibleBurst;
        return false;
    }
    uint8_t first[kNumConfigRegisters];
    for (size_t i = 0; i < kNumConfigRegisters; ++i) {
        first[i] = driver_.readRegister(kConfigRegisters[i]);
    }
    for (size_t i = 0; i < kNumConfigRegisters; ++i) {
        if (driver_.readRegister(kConfigRegisters[i]) != first[i]) {
            lastFailure_ = LinkFailure::kProbeInconsistentConfig;
            return false;
        }
    }
    return true;
}

LinkCycle SensorLink::runAbsentOrLost() {
    if (reprobeCountdown_ > 0) {
        --reprobeCountdown_;
        return {};
    }
    if (probe()) {
        startIdentifying();
    } else {
        reprobeCountdown_ = kReprobeIntervalCycles;
    }
    return {};
}

LinkCycle SensorLink::runIdentifying() {
    LinkCycle cycle{true, false, {}};
    cycle.isPlausible = driver_.readBurst(cycle.sample);
    ++identifyCycles_;
    if (!cycle.isPlausible) {
        failIdentifying(LinkFailure::kImplausibleBurst);
        return cycle;
    }
    if (identifyCycles_ > kIdentifyTimeoutCycles) {
        failIdentifying(LinkFailure::kIdentifyTimeout);
        return cycle;
    }
    if ((cycle.sample.status & frame::kStatusBusy) != 0) {
        return cycle;  // datasheet: no EEPROM access while busy
    }
    if (!readNextEepromBytes()) {
        failIdentifying(LinkFailure::kNoEepromAck);
        return cycle;
    }
    if (identifyIndex_ == kIdentifyBytes) {
        finishIdentifying(cycle.sample);
    }
    return cycle;
}

LinkCycle SensorLink::runOperational() {
    LinkCycle cycle{true, false, {}};
    cycle.isPlausible = driver_.readBurst(cycle.sample);
    if (cycle.isPlausible) {
        implausibleCount_ = 0;
        return cycle;
    }
    ++implausibleCount_;
    if (implausibleCount_ >= kLossThreshold) {
        enterNotPresent(LinkState::kLost, LinkFailure::kImplausibleBurst);
    }
    return cycle;
}

void SensorLink::startIdentifying() {
    state_ = LinkState::kIdentifying;
    identifyCycles_ = 0;
    identifyIndex_ = 0;
    identity_ = SensorIdentity{};
}

// Chip ID first, then the calibration block; one EEPROM byte per SPI frame.
bool SensorLink::readNextEepromBytes() {
    for (size_t n = 0; n < kEepromReadsPerCycle && identifyIndex_ < kIdentifyBytes; ++n) {
        const bool isChipId = identifyIndex_ < kChipIdLength;
        const size_t calIndex = identifyIndex_ - kChipIdLength;
        const uint16_t address = isChipId ? static_cast<uint16_t>(kChipIdAddress + identifyIndex_)
                                          : static_cast<uint16_t>(calblock::kEepromAddress + calIndex);
        uint8_t* target = isChipId ? &identity_.chipId[identifyIndex_] : &calBytes_[calIndex];
        if (!driver_.readEeprom(address, *target)) {
            return false;
        }
        ++identifyIndex_;
    }
    return true;
}

void SensorLink::finishIdentifying(const RawSample& lastSample) {
    identity_.asicEepromInvalid = isAsicEepromInvalid(lastSample.status);
    identity_.calibration = calblock::parse(calBytes_, sizeof(calBytes_));
    initialState_ = driver_.readChannelState();
    implausibleCount_ = 0;
    state_ = LinkState::kOperational;
    becameOperational_ = true;
    hasBeenOperational_ = true;
}

void SensorLink::failIdentifying(LinkFailure reason) {
    enterNotPresent(hasBeenOperational_ ? LinkState::kLost : LinkState::kAbsent, reason);
}

void SensorLink::enterNotPresent(LinkState state, LinkFailure reason) {
    state_ = state;
    lastFailure_ = reason;
    reprobeCountdown_ = kReprobeIntervalCycles;
}

}  // namespace senm3dx
