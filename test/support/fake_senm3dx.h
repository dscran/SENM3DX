// Simulated SENM3Dx behind the SpiTransport interface, for host tests of the driver and
// the state machines above it. Implements the frame formats of senm3dx_frame.h.
#pragma once

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "spi_transport.h"

namespace fake {

class Senm3dx final : public senm3dx::SpiTransport {
public:
    static constexpr uint8_t kStatus = 0x3F;
    static constexpr uint8_t kBusy = 0x20;

    uint8_t reg[256] = {};
    uint8_t eeprom[256] = {};

    // Behaviour knobs.
    bool present = true;
    uint8_t absentFill = 0x00;          // what MISO reads when no sensor answers
    size_t eepromAckIndex = 3;          // rx index of the 0xA5 acknowledge
    bool eepromAcks = true;
    int busyBurstsAfterGainWrite = 0;   // STATUS busy for this many burst reads after a G_CTRL write
    bool ignoreWrites = false;          // writes have no effect (read-back mismatch)
    int unstableRegister = -1;          // this register changes value on every read

    // Observations.
    std::vector<std::pair<uint8_t, uint8_t>> writes;  // (address, value)
    int eepromWriteAttempts = 0;
    int unknownCommands = 0;
    int burstReads = 0;
    int eepromReads = 0;

    Senm3dx() {
        reg[0x09] = 0x0F;  // CHANNEL_CTRL: X, Z, Y, temperature enabled
        reg[0x0E] = reg[0x0F] = reg[0x10] = 0x02;  // G150
        setAdc(32768, 32768, 32768, 23777);
    }

    void setAdc(uint16_t x, uint16_t y, uint16_t z, uint16_t t) {
        const uint16_t chipOrder[4] = {x, z, y, t};
        for (int i = 0; i < 4; ++i) {
            reg[0x40 + 2 * i] = static_cast<uint8_t>(chipOrder[i] & 0xFF);
            reg[0x41 + 2 * i] = static_cast<uint8_t>(chipOrder[i] >> 8);
        }
    }

    void setBusy(bool busy) {
        reg[kStatus] = busy ? (reg[kStatus] | kBusy) : (reg[kStatus] & ~kBusy);
    }

    void transfer(const uint8_t* tx, uint8_t* rx, size_t length) override {
        std::memset(rx, present ? 0x00 : absentFill, length);
        switch (tx[0]) {
            case 0x80: registerRead(tx[1], rx, length); break;
            case 0x00: registerWrite(tx, length); break;
            case 0x81: ++eepromReads; eepromRead(tx[1], rx, length); break;
            case 0x01: ++eepromWriteAttempts; break;
            default: ++unknownCommands; break;
        }
    }

private:
    int busyRemaining_ = 0;

    void registerRead(uint8_t address, uint8_t* rx, size_t length) {
        if (!present) {
            return;
        }
        if (address == kStatus) {
            countBurst();
        }
        for (size_t i = 3; i < length; ++i) {
            rx[i] = reg[(address + i - 3) & 0xFF];
        }
        if (address == unstableRegister) {
            ++reg[address];
        }
    }

    void countBurst() {
        ++burstReads;
        if (busyRemaining_ > 0) {
            --busyRemaining_;
            setBusy(busyRemaining_ > 0);
        }
    }

    void registerWrite(const uint8_t* tx, size_t length) {
        if (!present || length < 3) {
            return;
        }
        writes.emplace_back(tx[1], tx[2]);
        if (ignoreWrites) {
            return;
        }
        reg[tx[1]] = tx[2];
        const bool isGainCtrl = tx[1] >= 0x0E && tx[1] <= 0x10;
        if (isGainCtrl && busyBurstsAfterGainWrite > 0) {
            busyRemaining_ = busyBurstsAfterGainWrite;
            setBusy(true);
        }
    }

    void eepromRead(uint8_t address, uint8_t* rx, size_t length) {
        if (!present || !eepromAcks || eepromAckIndex + 1 >= length) {
            return;
        }
        rx[eepromAckIndex] = 0xA5;
        rx[eepromAckIndex + 1] = eeprom[address];
    }
};

}  // namespace fake
