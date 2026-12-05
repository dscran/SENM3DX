#include "senm3dx_frame.h"

#include <string.h>

namespace senm3dx {
namespace frame {
namespace {

uint16_t littleEndian(const uint8_t* bytes) {
    return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
}

bool allBytesEqual(const uint8_t* bytes, size_t length, uint8_t value) {
    for (size_t i = 0; i < length; ++i) {
        if (bytes[i] != value) {
            return false;
        }
    }
    return true;
}

// Chip CHANNEL_CTRL bit per logical axis X, Y, Z.
constexpr uint8_t kChannelCtrlBit[kNumAxes] = {kChannelCtrlX, kChannelCtrlY, kChannelCtrlZ};

}  // namespace

void buildRegisterRead(uint8_t* tx, size_t frameLength, uint8_t address) {
    memset(tx, 0, frameLength);
    tx[0] = kCmdRegisterRead;
    tx[1] = address;
}

void buildEepromRead(uint8_t* tx, uint8_t address) {
    memset(tx, 0, kEepromFrameLength);
    tx[0] = kCmdEepromRead;
    tx[1] = address;
}

RawSample decodeBurst(const uint8_t* rx) {
    const uint8_t* data = rx + kReadHeaderLength;
    RawSample sample{};
    sample.status = data[0];
    sample.axis[kAxisX] = littleEndian(data + 1);
    sample.axis[kAxisZ] = littleEndian(data + 3);
    sample.axis[kAxisY] = littleEndian(data + 5);
    sample.temperature = littleEndian(data + 7);
    return sample;
}

bool isPlausibleBurst(const uint8_t* rx) {
    const uint8_t* data = rx + kReadHeaderLength;
    if ((data[0] & kStatusReservedMask) != 0) {
        return false;
    }
    return !allBytesEqual(data, kBurstDataLength, 0x00) && !allBytesEqual(data, kBurstDataLength, 0xFF);
}

bool decodeEepromRead(const uint8_t* rx, uint8_t& value) {
    const size_t lastAckIndex = kEepromAckFirstIndex + kEepromMaxAckScan - 1;
    for (size_t i = kEepromAckFirstIndex; i <= lastAckIndex; ++i) {
        if (rx[i] == kEepromAck) {
            value = rx[i + 1];
            return true;
        }
    }
    return false;
}

uint8_t gainCtrlValue(uint8_t currentGainCtrl, uint8_t gainCode) {
    return static_cast<uint8_t>((currentGainCtrl & ~kGainCtrlMask) | (gainCode & kGainCtrlMask));
}

uint8_t channelCtrlValue(uint8_t currentChannelCtrl, uint8_t logicalEnableMask) {
    uint8_t value = static_cast<uint8_t>(currentChannelCtrl & ~kChannelCtrlAxesMask);
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        if ((logicalEnableMask & axisBit(axis)) != 0) {
            value |= kChannelCtrlBit[axis];
        }
    }
    return value | kChannelCtrlTemp;  // the temperature channel stays enabled (spec)
}

uint8_t gainCodeOf(uint8_t gainCtrl) {
    return gainCtrl & kGainCtrlMask;
}

uint8_t logicalEnableMaskOf(uint8_t channelCtrl) {
    uint8_t mask = 0;
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        if ((channelCtrl & kChannelCtrlBit[axis]) != 0) {
            mask |= axisBit(axis);
        }
    }
    return mask;
}

}  // namespace frame
}  // namespace senm3dx
