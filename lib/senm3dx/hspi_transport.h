// SENM3Dx on HSPI: SCLK 14, MISO 12, MOSI 13, CS 15; SPI mode 1, 2.8 MHz.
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
    // The ESP32 divider picks the nearest lower rate: 80 MHz / 29 = 2.76 MHz. 7.27 MHz
    // (80 / 11) failed on the jumper-wire setup; 2.8 MHz runs fine. Budget: burst max <= 200 us, operational cycle max <= 800 us (design).
    static constexpr uint32_t kClockHz = 2800000;

    HspiTransport() : spi_(HSPI), settings_(kClockHz, MSBFIRST, SPI_MODE1) {}

    void begin();
    void transfer(const uint8_t* tx, uint8_t* rx, size_t length) override;

private:
    SPIClass spi_;
    SPISettings settings_;
};

}  // namespace senm3dx

#endif  // ARDUINO
