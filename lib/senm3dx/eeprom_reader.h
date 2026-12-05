// Read-only access to a range of the sensor EEPROM, spread over acquisition cycles
// (serial `EEPROM?`, `CAL?`, `DBG:EEPROM`; design S4, generalised from v1 task 9.8).
//
// Advanced once per acquisition cycle with that cycle's STATUS byte: at most one
// single-byte EEPROM read per cycle, none while the sensor reports busy (datasheet: no
// EEPROM access while busy), and only while the sensor is operational. Uses
// Driver::readEeprom() only, so it cannot write.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "senm3dx_driver.h"

namespace senm3dx {

constexpr size_t kEepromSize = 256;
constexpr uint16_t kEepromFirstAddress = 0x100;  // datasheet numbering, 0x100-0x1FF
constexpr size_t kEepromKeyIndex = 0xFE;         // 0x1FE, 0xA5 when the key is valid
constexpr size_t kEepromChecksumIndex = 0xFF;    // 0x1FF
constexpr uint8_t kEepromKeyValid = 0xA5;

// Sum of `count` bytes mod 256. The ASIC accepts its EEPROM when all 256 bytes sum to 0.
uint8_t byteSum(const uint8_t* bytes, size_t count);

// Checksum byte that makes all 256 bytes sum to 0 mod 256 (-sum & 0xFF, never 256).
uint8_t expectedChecksum(const uint8_t (&eeprom)[kEepromSize]);

class EepromReader {
public:
    static constexpr uint32_t kBusyTimeoutCycles = 50;  // consecutive busy cycles

    enum class Step : uint8_t {
        kIdle,         // not running
        kSkippedBusy,  // no read this cycle
        kRead,         // one byte read
        kDone,         // last byte read
        kFailed,       // see failure()
    };

    enum class Failure : uint8_t { kNone, kNoAck, kBusyTimeout, kNotOperational };

    // False (and nothing started) unless 0x100 <= address and address + length <= 0x200.
    bool start(uint16_t address, size_t length);
    void abort() { isRunning_ = false; }
    bool isRunning() const { return isRunning_; }

    Step runCycle(Driver& driver, uint8_t status, bool isOperational);

    uint16_t address() const { return address_; }
    size_t length() const { return length_; }
    const uint8_t* bytes() const { return bytes_; }
    size_t count() const { return count_; }  // bytes read so far; on kFailed: failing index
    Failure failure() const { return failure_; }

private:
    Step fail(Failure failure);

    uint8_t bytes_[kEepromSize] = {};
    uint16_t address_ = kEepromFirstAddress;
    size_t length_ = 0;
    size_t count_ = 0;
    uint32_t busyCycles_ = 0;
    bool isRunning_ = false;
    Failure failure_ = Failure::kNone;
};

}  // namespace senm3dx
