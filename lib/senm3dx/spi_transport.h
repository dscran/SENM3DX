#pragma once

#include <stddef.h>
#include <stdint.h>

namespace senm3dx {

// One full-duplex SPI frame with chip select held for its whole length.
// Implemented by HspiTransport on the target and by a simulated chip in host tests.
class SpiTransport {
public:
    virtual void transfer(const uint8_t* tx, uint8_t* rx, size_t length) = 0;

protected:
    ~SpiTransport() = default;
};

}  // namespace senm3dx
