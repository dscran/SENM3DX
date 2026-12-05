#include "eeprom_reader.h"

#include "senm3dx_frame.h"

namespace senm3dx {

uint8_t byteSum(const uint8_t* bytes, size_t count) {
    uint8_t sum = 0;
    for (size_t i = 0; i < count; ++i) {
        sum = static_cast<uint8_t>(sum + bytes[i]);
    }
    return sum;
}

uint8_t expectedChecksum(const uint8_t (&eeprom)[kEepromSize]) {
    return static_cast<uint8_t>(-byteSum(eeprom, kEepromChecksumIndex) & 0xFF);
}

bool EepromReader::start(uint16_t address, size_t length) {
    const bool isInRange = address >= kEepromFirstAddress && length > 0 &&
                           address + length <= kEepromFirstAddress + kEepromSize;
    if (!isInRange) {
        return false;
    }
    address_ = address;
    length_ = length;
    count_ = 0;
    busyCycles_ = 0;
    isRunning_ = true;
    failure_ = Failure::kNone;
    return true;
}

EepromReader::Step EepromReader::fail(Failure failure) {
    isRunning_ = false;
    failure_ = failure;
    return Step::kFailed;
}

EepromReader::Step EepromReader::runCycle(Driver& driver, uint8_t status, bool isOperational) {
    if (!isRunning_) {
        return Step::kIdle;
    }
    if (!isOperational) {
        return fail(Failure::kNotOperational);
    }
    if ((status & frame::kStatusBusy) != 0) {
        if (++busyCycles_ > kBusyTimeoutCycles) {
            return fail(Failure::kBusyTimeout);
        }
        return Step::kSkippedBusy;
    }
    busyCycles_ = 0;
    if (!driver.readEeprom(static_cast<uint16_t>(address_ + count_), bytes_[count_])) {
        return fail(Failure::kNoAck);
    }
    ++count_;
    if (count_ < length_) {
        return Step::kRead;
    }
    isRunning_ = false;
    return Step::kDone;
}

}  // namespace senm3dx
