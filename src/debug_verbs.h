// Debug build: `DBG:` verbs of the serial protocol (serial-interface design S7; replaces the
// v1 single-key console). Reports, diagnostics, fault injection, the CHECK state machines and
// the suite. Runs in the UI task only; writes its responses through serial_port.
#pragma once

#ifdef SENM3DX_DEBUG

#include <stdint.h>

#include "debug_ring.h"
#include "request.h"
#include "ui_access.h"

namespace debug_verbs {

// Starts a DBG: request (except DBG:EEPROM, which serial_port reads as a service request).
// Returns true while the verb is still running; it writes its own response lines.
bool start(const serial_proto::Request& request, UiAccess& ui);

// Advances the running verb; true once it has written its terminal line.
bool poll(UiAccess& ui);

// ABORT: stops the running verb without a terminal line, switches fault injection off and
// restores the panel page.
void abort(UiAccess& ui);

void writeHelp();                              // HELP? lines of the DBG: verbs
void writeEepromTable(const uint8_t* eeprom);  // DBG:EEPROM: 256 bytes as data lines

// DBG:RAW collects the raw-frame records of the debug ring as data lines.
bool isCollectingRawFrames();
void onRawFrame(const debug::Record& record);

}  // namespace debug_verbs

#endif  // SENM3DX_DEBUG
