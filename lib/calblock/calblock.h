// Calibration block stored in the SENM3Dx spare EEPROM (spec: sensor-calibration-block).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "sensor_types.h"

namespace calblock {

constexpr uint16_t kEepromAddress = 0x180;
constexpr size_t kBlockLengthV1 = 60;    // bytes read from the sensor at startup
constexpr size_t kMaxBlockLength = 120;  // 0x180..0x1F7

enum class Status : uint8_t { kAbsent, kValid, kCorrupt };

// Decoded version 1 fields, indexed [gain code][axis].
struct Block {
    uint16_t calDateDays;  // days since 1970-01-01
    int16_t offset[senm3dx::kNumGains][senm3dx::kNumAxes];  // zero-field count - 32768
    int16_t sens[senm3dx::kNumGains][senm3dx::kNumAxes];    // deviation from nominal, 1e-5
    uint16_t tempZero;     // counts at 0 degC
    uint16_t tempSens;     // 0.01 counts/degC
};

struct ParseResult {
    Status status;
    Block block;  // meaningful only when status == kValid
};

// CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final XOR.
uint16_t crc16CcittFalse(const uint8_t* data, size_t length);

// Classifies and decodes a block image starting at kEepromAddress.
// `length` is the number of bytes available in `data`.
ParseResult parse(const uint8_t* data, size_t length);

}  // namespace calblock
