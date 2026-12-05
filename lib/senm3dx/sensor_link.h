// Sensor presence, identification and loss detection (spec: sensor-interface).
//
// Advanced once per acquisition cycle; every multi-cycle operation is a state, never a loop
// (design D12). Uses reads only: no state of this class ever writes to the sensor.
//
//   kAbsent / kLost --probe ok--> kIdentifying --done--> kOperational
//         ^   |  probe failed: retry after kReprobeIntervalCycles   |
//         |   +-------------------------------------------------------+ 10 implausible bursts
//         +------ identification failed (implausible, no EEPROM ack, busy timeout)
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "calblock.h"
#include "senm3dx_driver.h"
#include "sensor_types.h"

namespace senm3dx {

enum class LinkState : uint8_t { kAbsent, kIdentifying, kOperational, kLost };

// Why the last probe, identification or operation failed (diagnostics only).
enum class LinkFailure : uint8_t {
    kNone,
    kProbeImplausibleBurst,     // probe: burst failed the plausibility rules
    kProbeInconsistentConfig,   // probe: repeated config register reads differ
    kImplausibleBurst,          // identifying: implausible burst; operational: 10 in a row
    kNoEepromAck,               // identifying: no 0xA5 acknowledge within the scan window
    kIdentifyTimeout,           // identifying: busy for longer than kIdentifyTimeoutCycles
};

constexpr size_t kChipIdLength = 6;

struct SensorIdentity {
    uint8_t chipId[kChipIdLength];    // EEPROM 0x1F8-0x1FD
    bool asicEepromInvalid;           // STATUS checksum error or key invalid
    calblock::ParseResult calibration;
};

struct LinkCycle {
    bool hasSample;    // a burst was read this cycle
    bool isPlausible;  // ... and it passed the plausibility rules
    RawSample sample;
};

class SensorLink {
public:
    static constexpr uint32_t kReprobeIntervalCycles = 500;  // spec: at least once per second
    static constexpr uint32_t kLossThreshold = 10;           // consecutive implausible bursts
    // One single-byte EEPROM read frame per cycle (~207 us at the current 800 kHz SPI clock):
    // 4 per cycle overran the 1 ms cycle on every identification cycle. Identification then
    // takes ~66 cycles (chip ID + calibration block).
    static constexpr size_t kEepromReadsPerCycle = 1;
    static constexpr uint32_t kIdentifyTimeoutCycles = 1000;
    static constexpr uint16_t kChipIdAddress = 0x1F8;

    explicit SensorLink(Driver& driver) : driver_(driver) {}

    LinkCycle runCycle();

    LinkState state() const { return state_; }
    bool isOperational() const { return state_ == LinkState::kOperational; }
    const SensorIdentity& identity() const { return identity_; }
    LinkFailure lastFailure() const { return lastFailure_; }

    // Gain/channel state read at the end of identification (spec: initial state taken from
    // the sensor). Valid once isOperational().
    const ChannelState& initialChannelState() const { return initialState_; }

    // True exactly once after each transition into kOperational.
    bool takeBecameOperational();

    // Plausibility rules of the probe, without changing state (except lastFailure()).
    bool probe();

private:
    static constexpr size_t kIdentifyBytes = kChipIdLength + calblock::kBlockLengthV1;

    LinkCycle runAbsentOrLost();
    LinkCycle runIdentifying();
    LinkCycle runOperational();

    void startIdentifying();
    bool readNextEepromBytes();
    void finishIdentifying(const RawSample& lastSample);
    void failIdentifying(LinkFailure reason);
    void enterNotPresent(LinkState state, LinkFailure reason);

    Driver& driver_;
    LinkState state_ = LinkState::kAbsent;
    uint32_t reprobeCountdown_ = 0;  // probe immediately after power-up
    uint32_t implausibleCount_ = 0;
    uint32_t identifyCycles_ = 0;
    size_t identifyIndex_ = 0;
    uint8_t calBytes_[calblock::kBlockLengthV1] = {};
    SensorIdentity identity_{};
    ChannelState initialState_{};
    bool becameOperational_ = false;
    bool hasBeenOperational_ = false;  // later failures report kLost, not kAbsent
    LinkFailure lastFailure_ = LinkFailure::kNone;
};

}  // namespace senm3dx
