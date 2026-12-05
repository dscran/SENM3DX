// USB serial protocol in the UI task (spec: serial-interface; design S2, S5, S6).
//
// Owns `Serial`: line assembly, dispatch through serial_proto, the running-request state
// machine (one request at a time, ABORT), and the output policy. Responses always go out
// (through an outbox drained across UI polls); `#` lines only while enough TX buffer is
// left, otherwise they are dropped and counted.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "response.h"
#include "snapshot.h"
#include "ui_access.h"

namespace serial_port {

constexpr uint32_t kBaud = 115200;
constexpr size_t kTxBufferBytes = 2048;
constexpr size_t kLogReserveBytes = 768;  // TX buffer kept free for responses
constexpr size_t kMaxResponseLine = 704;  // EEPROM? 0x100 256: 512 hex digits + keys

// Start of the UI task: Serial on core 0, banner and setup failures as `#` lines.
void begin(bool isDisplayPresent, bool isEcatPresent);

// Every UI poll (10 ms): input, running request, debug-ring log lines, outbox.
void poll(UiAccess& ui);

// Response lines (data lines get a leading space if they would look like OK/ERR/#).
void writeData(const char* line);
void writeTerminal(const char* line);
void writeOk();
void writeErr(serial_proto::Error error);

// `#` line, without the `# ` prefix. Dropped and counted if the TX buffer is short.
void log(const char* format, ...) __attribute__((format(printf, 1, 2)));
uint32_t droppedLogLines();

// Writes everything pending, blocking (before a deliberate reset).
void flush();

// `model=SENM3DX fw=<version> chip=<12 hex digits>` (`*IDN?`, also used by DBG:SUITE).
void addIdentification(serial_proto::LineWriter& writer, const ui::Snapshot& snapshot);

}  // namespace serial_port
