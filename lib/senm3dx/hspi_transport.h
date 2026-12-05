// SENM3Dx on HSPI: SCLK 14, MISO 12, MOSI 13, CS 15; SPI mode 1, 7.8 MHz.
#pragma once

#ifdef ARDUINO

#include <Arduino.h>
#include <SPI.h>

#include "spi_transport.h"

namespace senm3dx {

class HspiTransport final : public SpiTransport {
public:
    static constexpr int8_t kPinSclk = 14;
    static constexpr int8_t kPinMiso = 12;
    static constexpr int8_t kPinMosi = 13;
    static constexpr int8_t kPinCs = 15;
    // Level shifter verified at 7.8 MHz; the ESP32 divider picks the nearest lower rate
    // (80 MHz / 11 = 7.27 MHz).
    static constexpr uint32_t kClockHz = 800000;

    HspiTransport() : spi_(HSPI), settings_(kClockHz, MSBFIRST, SPI_MODE1) {}

    void begin();
    void transfer(const uint8_t* tx, uint8_t* rx, size_t length) override;

private:
    SPIClass spi_;
    SPISettings settings_;
};

}  // namespace senm3dx

#endif  // ARDUINO
