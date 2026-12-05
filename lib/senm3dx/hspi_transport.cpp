#ifdef ARDUINO

#include "hspi_transport.h"


namespace senm3dx {

void HspiTransport::begin() {
    pinMode(kPinCs, OUTPUT);
    digitalWrite(kPinCs, HIGH);
    spi_.begin(kPinSclk, kPinMiso, kPinMosi, -1);  // chip select is driven manually
}

void HspiTransport::transfer(const uint8_t* tx, uint8_t* rx, size_t length) {
    spi_.beginTransaction(settings_);
    digitalWrite(kPinCs, LOW);
    spi_.transferBytes(tx, rx, length);
    digitalWrite(kPinCs, HIGH);
    spi_.endTransaction();
}

}  // namespace senm3dx

#endif  // ARDUINO
