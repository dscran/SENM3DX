#include "calblock.h"

namespace calblock {
namespace {

constexpr uint8_t kMagic0 = 0x4D;  // 'M'
constexpr uint8_t kMagic1 = 0x33;  // '3'
constexpr uint8_t kVersion1 = 1;

// Field offsets within a version 1 block.
constexpr size_t kOffVersion = 2;
constexpr size_t kOffLength = 3;
constexpr size_t kOffCalDate = 4;
constexpr size_t kOffOffsets = 6;
constexpr size_t kOffSens = 30;
constexpr size_t kOffTempZero = 54;
constexpr size_t kOffTempSens = 56;
constexpr size_t kOffCrc = 58;

uint16_t readU16(const uint8_t* data, size_t offset) {
    return static_cast<uint16_t>(data[offset] | (data[offset + 1] << 8));
}

int16_t readI16(const uint8_t* data, size_t offset) {
    return static_cast<int16_t>(readU16(data, offset));
}

bool hasMagic(const uint8_t* data, size_t length) {
    return length >= 2 && data[0] == kMagic0 && data[1] == kMagic1;
}

bool isIntactV1(const uint8_t* data, size_t length) {
    if (length < kBlockLengthV1) {
        return false;
    }
    if (data[kOffVersion] != kVersion1 || data[kOffLength] != kBlockLengthV1) {
        return false;
    }
    return crc16CcittFalse(data, kOffCrc) == readU16(data, kOffCrc);
}

// Per-gain, per-axis int16 table at `base`; entry [gain][axis] at base + 2 * (gain * 3 + axis).
void readTable(const uint8_t* data, size_t base,
               int16_t (&table)[senm3dx::kNumGains][senm3dx::kNumAxes]) {
    for (size_t gain = 0; gain < senm3dx::kNumGains; ++gain) {
        for (size_t axis = 0; axis < senm3dx::kNumAxes; ++axis) {
            table[gain][axis] = readI16(data, base + 2 * (gain * senm3dx::kNumAxes + axis));
        }
    }
}

Block decodeV1(const uint8_t* data) {
    Block block{};
    block.calDateDays = readU16(data, kOffCalDate);
    readTable(data, kOffOffsets, block.offset);
    readTable(data, kOffSens, block.sens);
    block.tempZero = readU16(data, kOffTempZero);
    block.tempSens = readU16(data, kOffTempSens);
    return block;
}

}  // namespace

uint16_t crc16CcittFalse(const uint8_t* data, size_t length) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; ++i) {
        crc ^= static_cast<uint16_t>(data[i] << 8);
        for (int bit = 0; bit < 8; ++bit) {
            const bool msbSet = (crc & 0x8000) != 0;
            crc = static_cast<uint16_t>(crc << 1);
            if (msbSet) {
                crc ^= 0x1021;
            }
        }
    }
    return crc;
}

ParseResult parse(const uint8_t* data, size_t length) {
    if (!hasMagic(data, length)) {
        return {Status::kAbsent, {}};
    }
    if (!isIntactV1(data, length)) {
        return {Status::kCorrupt, {}};
    }
    return {Status::kValid, decodeV1(data)};
}

}  // namespace calblock
