// Debug build: SPI transport wrapper that times burst and EEPROM read frames (design D12
// "Verification instrumentation"). Runs in the acquisition task; only updates counters.
#pragma once

#ifdef SENM3DX_DEBUG

#include <esp_timer.h>

#include "debug_stats.h"
#include "senm3dx_frame.h"
#include "spi_transport.h"

namespace acquisition {

class TimedTransport final : public senm3dx::SpiTransport {
public:
    explicit TimedTransport(senm3dx::SpiTransport& inner) : inner_(inner) {}

    // Where this cycle's frames are recorded; nullptr records nothing (absent/lost probing).
    void setTarget(debug::PhaseTimings* target) { target_ = target; }

    void transfer(const uint8_t* tx, uint8_t* rx, size_t length) override {
        const int64_t startUs = esp_timer_get_time();
        inner_.transfer(tx, rx, length);
        debug::TimingStat* stat = statFor(tx, length);
        if (stat != nullptr) {
            stat->add(static_cast<uint32_t>(esp_timer_get_time() - startUs));
        }
    }

private:
    // The diagnostic dump frames have other lengths and are not counted.
    debug::TimingStat* statFor(const uint8_t* tx, size_t length) const {
        if (target_ == nullptr) {
            return nullptr;
        }
        namespace frame = senm3dx::frame;
        if (tx[0] == frame::kCmdRegisterRead && tx[1] == frame::kRegStatus && length == frame::kBurstFrameLength) {
            return &target_->burst;
        }
        if (tx[0] == frame::kCmdEepromRead && length == frame::kEepromFrameLength) {
            return &target_->eepromRead;
        }
        return nullptr;
    }

    senm3dx::SpiTransport& inner_;
    debug::PhaseTimings* target_ = nullptr;
};

}  // namespace acquisition

#endif  // SENM3DX_DEBUG
