// SENM3Dx register/EEPROM access (spec: sensor-interface; design D3).
//
// Reads are general. The only writes are setGain() and setChannelEnable(): read-modify-write
// of the documented bits, followed by read-back. There is no generic register write and no
// EEPROM write in this firmware.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "sensor_types.h"
#include "spi_transport.h"

namespace senm3dx {

class Driver {
public:
    explicit Driver(SpiTransport& spi) : spi_(spi) {}

    // STATUS + X/Z/Y/T ADC in one contiguous read. Returns the plausibility of the frame.
    bool readBurst(RawSample& sample);

    uint8_t readRegister(uint8_t address);

    // `address` as numbered in the datasheet (0x100-0x1FF). False if no acknowledge.
    bool readEeprom(uint16_t address, uint8_t& value);

    ChannelState readChannelState();

    // Return the read-back gain code / logical enable mask.
    uint8_t setGain(size_t axis, uint8_t gainCode);
    uint8_t setChannelEnable(uint8_t logicalEnableMask);

    // Diagnostics: complete response frames of the read commands (header bytes included).
    // Read-only like everything except setGain/setChannelEnable.
    static constexpr size_t kMaxDiagnosticFrameLength = 64;
    void readBurstFrame(uint8_t* rx, size_t length);                     // length <= 64
    void readEepromFrame(uint16_t address, uint8_t* rx, size_t length);  // length <= 64

    // Fault injection for on-target tests (debug builds): every burst reads as implausible.
    void setInjectImplausibleFrames(bool inject) { injectImplausible_ = inject; }

#ifdef SENM3DX_DEBUG
    // SPI write frames issued so far, counted in writeRegister(), the only write path.
    uint32_t writeFrames() const { return writeFrames_; }
#endif

private:
    void writeRegister(uint8_t address, uint8_t value);

    SpiTransport& spi_;
    bool injectImplausible_ = false;
#ifdef SENM3DX_DEBUG
    uint32_t writeFrames_ = 0;
#endif
};

}  // namespace senm3dx
