// EtherCAT process data image and command handshake (spec: ethercat-interface).
// Byte-level, independent of the Easy Configurator header; src/ecat_port.cpp checks that
// header against these offsets with static_assert.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "arbiter.h"
#include "calblock.h"
#include "conversion.h"
#include "sensor_types.h"

namespace ecat_pdo {

// Input image (device -> master), little-endian.
constexpr size_t kInputSize = 33;
constexpr size_t kOffFieldX = 0;
constexpr size_t kOffFieldY = 4;
constexpr size_t kOffFieldZ = 8;
constexpr size_t kOffTemperature = 12;
constexpr size_t kOffSampleCounter = 16;
constexpr size_t kOffRawX = 18;
constexpr size_t kOffRawY = 20;
constexpr size_t kOffRawZ = 22;
constexpr size_t kOffRawT = 24;
constexpr size_t kOffGainX = 26;
constexpr size_t kOffGainY = 27;
constexpr size_t kOffGainZ = 28;
constexpr size_t kOffChannelEnable = 29;
constexpr size_t kOffChipStatus = 30;
constexpr size_t kOffDeviceFlags = 31;
constexpr size_t kOffCmdAck = 32;

// Output image (master -> device).
constexpr size_t kOutputSize = 6;
constexpr size_t kOffOutGainX = 0;
constexpr size_t kOffOutGainY = 1;
constexpr size_t kOffOutGainZ = 2;
constexpr size_t kOffOutChannelEnable = 3;
constexpr size_t kOffOutCmdMask = 4;
constexpr size_t kOffOutCmdCounter = 5;

// DeviceFlags bits.
constexpr uint8_t kFlagDataValid = 0x01;
constexpr uint8_t kFlagSensorOperational = 0x02;
constexpr uint8_t kFlagCalValid = 0x04;
constexpr uint8_t kFlagCalCorrupt = 0x08;
constexpr uint8_t kFlagAsicEepromInvalid = 0x10;
constexpr uint8_t kFlagOverrange = 0x20;
constexpr uint8_t kFlagCmdError = 0x40;

// CmdMask: bits 0-2 apply GainX/Y/Z, bits 3-5 apply ChannelEnable X/Y/Z.
constexpr uint8_t kCmdMaskGainShift = 0;
constexpr uint8_t kCmdMaskEnableShift = 3;

struct InputData {
    conversion::Measurement measurement;
    senm3dx::RawSample raw;
    uint16_t sampleCounter;
    senm3dx::ChannelState state;
    bool isDataValid;
    bool isSensorOperational;
    calblock::Status calStatus;
    bool isAsicEepromInvalid;
    bool isCmdError;
    uint8_t cmdAck;
};

uint8_t deviceFlags(const InputData& data);

// Fields are NaN unless the data is valid (and, per axis, the channel is enabled).
void packInputs(const InputData& data, uint8_t (&image)[kInputSize]);

struct Outputs {
    uint8_t gain[senm3dx::kNumAxes];
    uint8_t channelEnable;
    uint8_t cmdMask;
    uint8_t cmdCounter;
};

Outputs unpackOutputs(const uint8_t (&image)[kOutputSize]);

arbiter::Command commandFrom(const Outputs& outputs);

// Edge-triggered command handshake (CmdCounter / CmdAck / CmdError).
class Handshake {
public:
    // `isOutputValid`: EtherCAT state is OP and the SM watchdog is not active (EasyCAT
    // zeroes the output buffer otherwise). Returns true and fills `command` when the PLC
    // issued a new command; at most one PLC command is in flight at a time.
    bool poll(bool isOutputValid, const Outputs& outputs, arbiter::Command& command);

    // Outcome of the PLC command `tag`, from the arbiter.
    void onOutcome(uint8_t tag, bool isError);

    uint8_t cmdAck() const { return cmdAck_; }
    bool isCmdError() const { return isCmdError_; }

private:
    bool wasOutputValid_ = false;
    bool isInFlight_ = false;
    bool isInFlightStale_ = false;  // issued before the last baseline: its outcome is not acked
    uint8_t cmdAck_ = 0;
    bool isCmdError_ = false;
};

}  // namespace ecat_pdo
