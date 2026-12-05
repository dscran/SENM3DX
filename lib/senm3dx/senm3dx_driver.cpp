#include "senm3dx_driver.h"

#include "senm3dx_frame.h"

namespace senm3dx {

bool Driver::readBurst(RawSample& sample) {
    uint8_t tx[frame::kBurstFrameLength];
    uint8_t rx[frame::kBurstFrameLength];
    frame::buildRegisterRead(tx, sizeof(tx), frame::kRegStatus);
    spi_.transfer(tx, rx, sizeof(tx));
    sample = frame::decodeBurst(rx);
    return frame::isPlausibleBurst(rx) && !injectImplausible_;
}

uint8_t Driver::readRegister(uint8_t address) {
    uint8_t tx[frame::kRegisterReadFrameLength];
    uint8_t rx[frame::kRegisterReadFrameLength];
    frame::buildRegisterRead(tx, sizeof(tx), address);
    spi_.transfer(tx, rx, sizeof(tx));
    return rx[frame::kReadHeaderLength];
}

bool Driver::readEeprom(uint16_t address, uint8_t& value) {
    uint8_t tx[frame::kEepromFrameLength];
    uint8_t rx[frame::kEepromFrameLength];
    frame::buildEepromRead(tx, static_cast<uint8_t>(address & 0xFF));
    spi_.transfer(tx, rx, sizeof(tx));
    return frame::decodeEepromRead(rx, value);
}

void Driver::readBurstFrame(uint8_t* rx, size_t length) {
    uint8_t tx[kMaxDiagnosticFrameLength];
    const size_t frameLength = length < sizeof(tx) ? length : sizeof(tx);
    frame::buildRegisterRead(tx, frameLength, frame::kRegStatus);
    spi_.transfer(tx, rx, frameLength);
}

void Driver::readEepromFrame(uint16_t address, uint8_t* rx, size_t length) {
    uint8_t tx[kMaxDiagnosticFrameLength] = {};
    const size_t frameLength = length < sizeof(tx) ? length : sizeof(tx);
    tx[0] = frame::kCmdEepromRead;
    tx[1] = static_cast<uint8_t>(address & 0xFF);
    spi_.transfer(tx, rx, frameLength);
}

ChannelState Driver::readChannelState() {
    ChannelState state{};
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        state.gain[axis] = frame::gainCodeOf(readRegister(frame::kRegGainCtrl[axis]));
    }
    state.enableMask = frame::logicalEnableMaskOf(readRegister(frame::kRegChannelCtrl));
    return state;
}

uint8_t Driver::setGain(size_t axis, uint8_t gainCode) {
    const uint8_t address = frame::kRegGainCtrl[axis];
    writeRegister(address, frame::gainCtrlValue(readRegister(address), gainCode));
    return frame::gainCodeOf(readRegister(address));
}

uint8_t Driver::setChannelEnable(uint8_t logicalEnableMask) {
    const uint8_t current = readRegister(frame::kRegChannelCtrl);
    writeRegister(frame::kRegChannelCtrl, frame::channelCtrlValue(current, logicalEnableMask));
    return frame::logicalEnableMaskOf(readRegister(frame::kRegChannelCtrl));
}

void Driver::writeRegister(uint8_t address, uint8_t value) {
    constexpr uint8_t kCmdRegisterWrite = 0x00;
    const uint8_t tx[] = {kCmdRegisterWrite, address, value};
    uint8_t rx[sizeof(tx)];
    spi_.transfer(tx, rx, sizeof(tx));
#ifdef SENM3DX_DEBUG
    ++writeFrames_;
#endif
}

}  // namespace senm3dx
