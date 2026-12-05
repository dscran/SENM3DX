#ifdef SENM3DX_DEBUG

#include "eeprom_dump.h"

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

void EepromDump::start() {
    count_ = 0;
    busyCycles_ = 0;
    isRunning_ = true;
    failure_ = Failure::kNone;
}

EepromDump::Step EepromDump::fail(Failure failure) {
    isRunning_ = false;
    failure_ = failure;
    return Step::kFailed;
}

EepromDump::Step EepromDump::runCycle(Driver& driver, uint8_t status) {
    if (!isRunning_) {
        return Step::kIdle;
    }
    if ((status & frame::kStatusBusy) != 0) {
        if (++busyCycles_ > kBusyTimeoutCycles) {
            return fail(Failure::kBusyTimeout);
        }
        return Step::kSkippedBusy;
    }
    busyCycles_ = 0;
    const uint16_t address = static_cast<uint16_t>(kEepromFirstAddress + count_);
    if (!driver.readEeprom(address, bytes_[count_])) {
        return fail(Failure::kNoAck);
    }
    ++count_;
    if (count_ < kEepromSize) {
        return Step::kRead;
    }
    isRunning_ = false;
    return Step::kDone;
}

}  // namespace senm3dx

#endif  // SENM3DX_DEBUG
