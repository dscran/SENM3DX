// SENM3Dx SPI frame layout and pure encode/decode helpers (datasheet sections 8, 9).
//
// Register read:  tx = 0x80, address, 0x00 (turnaround), 0x00 x n  -> data from rx[3]
// Register write: tx = 0x00, address, data (only inside Driver::setGain/setChannelEnable)
// EEPROM read:    tx = 0x81, address (low 8 bits of 0x1xx), 0x00 x ... ; the ASIC answers
//                 0xA5 (acknowledge) followed by the data byte, at the earliest at rx[2].
// There is deliberately no EEPROM write command in this firmware (design D3).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "sensor_types.h"

namespace senm3dx {
namespace frame {

constexpr uint8_t kCmdRegisterRead = 0x80;
constexpr uint8_t kCmdEepromRead = 0x81;

constexpr uint8_t kRegChannelCtrl = 0x09;
constexpr uint8_t kRegStatus = 0x3F;  // burst: STATUS, X L/H, Z L/H, Y L/H, T L/H
// G_CTRL register per logical axis X, Y, Z (chip addresses: X 0x0E, Z 0x0F, Y 0x10).
constexpr uint8_t kRegGainCtrl[kNumAxes] = {0x0E, 0x10, 0x0F};

constexpr size_t kReadHeaderLength = 3;
constexpr size_t kRegisterReadFrameLength = kReadHeaderLength + 1;
constexpr size_t kBurstDataLength = 9;
constexpr size_t kBurstFrameLength = kReadHeaderLength + kBurstDataLength;

// STATUS bits (datasheet Table 28).
constexpr uint8_t kStatusEepromChecksumError = 0x01;
constexpr uint8_t kStatusEepromKeyInvalid = 0x02;
constexpr uint8_t kStatusBusy = 0x20;
constexpr uint8_t kStatusReservedMask = 0xC0;

// CHANNEL_CTRL bits (chip order X, Z, Y) and the temperature enable.
constexpr uint8_t kChannelCtrlX = 0x01;
constexpr uint8_t kChannelCtrlZ = 0x02;
constexpr uint8_t kChannelCtrlY = 0x04;
constexpr uint8_t kChannelCtrlTemp = 0x08;
constexpr uint8_t kChannelCtrlAxesMask = kChannelCtrlX | kChannelCtrlY | kChannelCtrlZ;

constexpr uint8_t kGainCtrlMask = 0x03;

constexpr uint8_t kEepromAck = 0xA5;
constexpr size_t kEepromAckFirstIndex = 2;
constexpr size_t kEepromMaxAckScan = 16;
constexpr size_t kEepromFrameLength = kEepromAckFirstIndex + kEepromMaxAckScan + 1;

// tx frames; `tx` must hold the respective k...FrameLength bytes.
void buildRegisterRead(uint8_t* tx, size_t frameLength, uint8_t address);
void buildEepromRead(uint8_t* tx, uint8_t address);

// Burst frame (kBurstFrameLength bytes) -> sample in logical axis order.
RawSample decodeBurst(const uint8_t* rx);

// Plausibility rules for a burst: reserved STATUS bits 7:6 clear, and the data bytes are
// neither all 0x00 nor all 0xFF (floating or shorted MISO).
bool isPlausibleBurst(const uint8_t* rx);

// Scans an EEPROM read response (kEepromFrameLength bytes) for the acknowledge.
// Returns false if no acknowledge followed by a data byte was found.
bool decodeEepromRead(const uint8_t* rx, uint8_t& value);

// Read-modify-write values: only the specified bits change.
uint8_t gainCtrlValue(uint8_t currentGainCtrl, uint8_t gainCode);
uint8_t channelCtrlValue(uint8_t currentChannelCtrl, uint8_t logicalEnableMask);

uint8_t gainCodeOf(uint8_t gainCtrl);
uint8_t logicalEnableMaskOf(uint8_t channelCtrl);

}  // namespace frame
}  // namespace senm3dx
