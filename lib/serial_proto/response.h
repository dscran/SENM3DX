// Serial protocol response lines (spec: serial-interface "Response structure"; design S1).
// Pure: builds one line at a time into a caller-provided buffer, without the line ending.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "request.h"

namespace serial_proto {

// Appends text and `key=value` pairs to a NUL-terminated line. Overflow truncates the line
// and is reported by isOverflowed().
class LineWriter {
public:
    LineWriter(char* buffer, size_t size);

    LineWriter& text(const char* text);
    LineWriter& uintValue(const char* key, uint32_t value);
    LineWriter& intValue(const char* key, int32_t value);
    LineWriter& hex8(const char* key, uint8_t value);    // key=0x1F
    LineWriter& hex16(const char* key, uint16_t value);  // key=0x100
    LineWriter& hexBytes(const char* key, const uint8_t* bytes, size_t count);  // key=00A5..
    LineWriter& list(const char* key, const uint8_t* values, size_t count);     // key=1,2,3
    LineWriter& string(const char* key, const char* value);
    // `decimals` after the point; non-finite values are written as `nan`.
    LineWriter& number(const char* key, double value, int decimals);

    const char* line() const { return buffer_; }
    size_t length() const { return length_; }
    bool isOverflowed() const { return isOverflowed_; }

private:
    void append(const char* text);
    void appendKey(const char* key);

    char* buffer_;
    size_t size_;
    size_t length_ = 0;
    bool isOverflowed_ = false;
};

// Terminal lines: "OK" / "ERR <code>"; continue with key=value pairs on the returned writer.
LineWriter& startOk(LineWriter& writer);
LineWriter& startErr(LineWriter& writer, Error error);

// Guard for data lines: true if `line` would be taken for a terminal or unsolicited line
// (starts with OK or ERR, any case, or with #). Such a data line is sent with a leading space.
bool isReservedStart(const char* line);

// EtherCAT state as a payload token: absent (no EasyCAT board), init, preop, boot, safeop,
// op, unknown; from the EasyCAT MainTask() status (ESM state in bits 3:0).
const char* ecatStateToken(bool isEcatPresent, uint8_t ecatStatus);

}  // namespace serial_proto
