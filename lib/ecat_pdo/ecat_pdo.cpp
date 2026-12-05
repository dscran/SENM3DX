#include "ecat_pdo.h"

#include <math.h>
#include <string.h>

using senm3dx::kAxisX;
using senm3dx::kAxisY;
using senm3dx::kAxisZ;

namespace ecat_pdo {
namespace {

// The ESP32 and EtherCAT are both little-endian, so values are copied byte for byte.
void putFloat(uint8_t* image, size_t offset, float value) {
    memcpy(image + offset, &value, sizeof(value));
}

void putU16(uint8_t* image, size_t offset, uint16_t value) {
    image[offset] = static_cast<uint8_t>(value & 0xFF);
    image[offset + 1] = static_cast<uint8_t>(value >> 8);
}

float fieldOrNan(const InputData& data, size_t axis) {
    if (!data.isDataValid || !data.state.isEnabled(axis)) {
        return NAN;
    }
    return data.measurement.field[axis];
}

}  // namespace

uint8_t deviceFlags(const InputData& data) {
    uint8_t flags = 0;
    if (data.isDataValid) flags |= kFlagDataValid;
    if (data.isSensorOperational) flags |= kFlagSensorOperational;
    if (data.calStatus == calblock::Status::kValid) flags |= kFlagCalValid;
    if (data.calStatus == calblock::Status::kCorrupt) flags |= kFlagCalCorrupt;
    if (data.isAsicEepromInvalid) flags |= kFlagAsicEepromInvalid;
    if (data.isDataValid && data.measurement.overrangeMask != 0) flags |= kFlagOverrange;
    if (data.isCmdError) flags |= kFlagCmdError;
    return flags;
}

void packInputs(const InputData& data, uint8_t (&image)[kInputSize]) {
    putFloat(image, kOffFieldX, fieldOrNan(data, kAxisX));
    putFloat(image, kOffFieldY, fieldOrNan(data, kAxisY));
    putFloat(image, kOffFieldZ, fieldOrNan(data, kAxisZ));
    putFloat(image, kOffTemperature, data.isDataValid ? data.measurement.temperature : NAN);
    putU16(image, kOffSampleCounter, data.sampleCounter);
    putU16(image, kOffRawX, data.raw.axis[kAxisX]);
    putU16(image, kOffRawY, data.raw.axis[kAxisY]);
    putU16(image, kOffRawZ, data.raw.axis[kAxisZ]);
    putU16(image, kOffRawT, data.raw.temperature);
    image[kOffGainX] = data.state.gain[kAxisX];
    image[kOffGainY] = data.state.gain[kAxisY];
    image[kOffGainZ] = data.state.gain[kAxisZ];
    image[kOffChannelEnable] = data.state.enableMask;
    image[kOffChipStatus] = data.raw.status;
    image[kOffDeviceFlags] = deviceFlags(data);
    image[kOffCmdAck] = data.cmdAck;
}

Outputs unpackOutputs(const uint8_t (&image)[kOutputSize]) {
    return {{image[kOffOutGainX], image[kOffOutGainY], image[kOffOutGainZ]},
            image[kOffOutChannelEnable],
            image[kOffOutCmdMask],
            image[kOffOutCmdCounter]};
}

arbiter::Command commandFrom(const Outputs& outputs) {
    const uint8_t gainSelect = (outputs.cmdMask >> kCmdMaskGainShift) & senm3dx::kAllAxesMask;
    const uint8_t enableSelect = (outputs.cmdMask >> kCmdMaskEnableShift) & senm3dx::kAllAxesMask;
    return arbiter::plcSet(outputs.cmdCounter, gainSelect, outputs.gain, enableSelect, outputs.channelEnable);
}

bool Handshake::poll(bool isOutputValid, const Outputs& outputs, arbiter::Command& command) {
    const bool isEnteringValid = isOutputValid && !wasOutputValid_;
    wasOutputValid_ = isOutputValid;
    if (!isOutputValid) {
        return false;
    }
    if (isEnteringValid) {
        cmdAck_ = outputs.cmdCounter;  // baseline: whatever the PLC left there is not a command
        isInFlightStale_ = isInFlight_;
        return false;
    }
    if (isInFlight_ || outputs.cmdCounter == cmdAck_) {
        return false;
    }
    command = commandFrom(outputs);
    isInFlight_ = true;
    isInFlightStale_ = false;
    return true;
}

void Handshake::onOutcome(uint8_t tag, bool isError) {
    isInFlight_ = false;
    if (isInFlightStale_) {
        isInFlightStale_ = false;
        return;
    }
    cmdAck_ = tag;
    isCmdError_ = isError;
}

}  // namespace ecat_pdo
