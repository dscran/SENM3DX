// Axis and gain identifiers shared by all modules.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace senm3dx {

// Logical axis order used everywhere outside the SPI frame decoder (the chip's
// register order is X, Z, Y).
enum Axis : uint8_t { kAxisX = 0, kAxisY = 1, kAxisZ = 2 };
constexpr size_t kNumAxes = 3;

// Gain code = value of G_CTRL bits 1:0.
enum GainCode : uint8_t { kG3000 = 0, kG1500 = 1, kG150 = 2, kG15 = 3 };
constexpr size_t kNumGains = 4;

constexpr bool isValidGainCode(uint8_t code) { return code < kNumGains; }

// Channel-enable mask in logical axis order: bit0 X, bit1 Y, bit2 Z (as in the PDO).
constexpr uint8_t axisBit(size_t axis) { return static_cast<uint8_t>(1u << axis); }
constexpr uint8_t kAllAxesMask = 0x07;

// Gain and channel-enable state of the sensor, in logical axis order.
struct ChannelState {
    uint8_t gain[kNumAxes];  // gain codes
    uint8_t enableMask;      // see axisBit()

    bool isEnabled(size_t axis) const { return (enableMask & axisBit(axis)) != 0; }
};

// One burst read, in logical axis order.
struct RawSample {
    uint8_t status;              // STATUS register
    uint16_t axis[kNumAxes];     // ADC counts
    uint16_t temperature;        // ADC counts
};

}  // namespace senm3dx
