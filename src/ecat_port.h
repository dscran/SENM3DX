// EasyCAT access for the acquisition task. Only ecat_port.cpp includes EasyCAT.h.
#pragma once

#include <stdint.h>

#include "ecat_pdo.h"

namespace ecat_port {

constexpr uint8_t kEsmOp = 0x08;
constexpr uint8_t kEsmMask = 0x0F;
constexpr uint8_t kWatchdogFlag = 0x80;

// LAN9252 reset and detection over VSPI (CS 5). Call once from setup().
bool init();

// Inputs are sent and outputs received by mainTask(); returns its ESM/watchdog status.
void writeInputs(const uint8_t (&image)[ecat_pdo::kInputSize]);
uint8_t mainTask();
void readOutputs(uint8_t (&image)[ecat_pdo::kOutputSize]);

// Outputs hold PLC data only in OP with the SM watchdog inactive; EasyCAT zeroes them otherwise.
inline bool areOutputsValid(uint8_t status) {
    return (status & kEsmMask) == kEsmOp && (status & kWatchdogFlag) == 0;
}

}  // namespace ecat_port
