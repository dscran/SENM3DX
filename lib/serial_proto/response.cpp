#include "response.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace serial_proto {
namespace {

char upper(char c) {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

bool startsWithIgnoreCase(const char* line, const char* prefix) {
    for (; *prefix != '\0'; ++line, ++prefix) {
        if (upper(*line) != *prefix) {
            return false;
        }
    }
    return true;
}

}  // namespace

LineWriter::LineWriter(char* buffer, size_t size) : buffer_(buffer), size_(size) {
    if (size_ > 0) {
        buffer_[0] = '\0';
    }
}

void LineWriter::append(const char* text) {
    for (; *text != '\0'; ++text) {
        if (length_ + 1 >= size_) {
            isOverflowed_ = true;
            return;
        }
        buffer_[length_++] = *text;
    }
    buffer_[length_] = '\0';
}

void LineWriter::appendKey(const char* key) {
    if (length_ > 0) {
        append(" ");
    }
    append(key);
    append("=");
}

LineWriter& LineWriter::text(const char* text) {
    append(text);
    return *this;
}

LineWriter& LineWriter::uintValue(const char* key, uint32_t value) {
    char digits[12];
    snprintf(digits, sizeof(digits), "%lu", static_cast<unsigned long>(value));
    appendKey(key);
    append(digits);
    return *this;
}

LineWriter& LineWriter::intValue(const char* key, int32_t value) {
    char digits[13];
    snprintf(digits, sizeof(digits), "%ld", static_cast<long>(value));
    appendKey(key);
    append(digits);
    return *this;
}

LineWriter& LineWriter::hex8(const char* key, uint8_t value) {
    char digits[5];
    snprintf(digits, sizeof(digits), "0x%02X", value);
    appendKey(key);
    append(digits);
    return *this;
}

LineWriter& LineWriter::hex16(const char* key, uint16_t value) {
    char digits[7];
    snprintf(digits, sizeof(digits), "0x%X", value);
    appendKey(key);
    append(digits);
    return *this;
}

LineWriter& LineWriter::hexBytes(const char* key, const uint8_t* bytes, size_t count) {
    appendKey(key);
    for (size_t i = 0; i < count; ++i) {
        char digits[3];
        snprintf(digits, sizeof(digits), "%02X", bytes[i]);
        append(digits);
    }
    return *this;
}

LineWriter& LineWriter::list(const char* key, const uint8_t* values, size_t count) {
    appendKey(key);
    for (size_t i = 0; i < count; ++i) {
        char digits[5];
        snprintf(digits, sizeof(digits), i == 0 ? "%u" : ",%u", static_cast<unsigned>(values[i]));
        append(digits);
    }
    return *this;
}

LineWriter& LineWriter::string(const char* key, const char* value) {
    appendKey(key);
    append(value);
    return *this;
}

LineWriter& LineWriter::number(const char* key, double value, int decimals) {
    appendKey(key);
    if (!isfinite(value)) {
        append("nan");
        return *this;
    }
    char digits[32];
    snprintf(digits, sizeof(digits), "%.*f", decimals, value);
    append(digits);
    return *this;
}

LineWriter& startOk(LineWriter& writer) {
    return writer.text("OK");
}

LineWriter& startErr(LineWriter& writer, Error error) {
    return writer.text("ERR ").text(errorCode(error));
}

const char* ecatStateToken(bool isEcatPresent, uint8_t ecatStatus) {
    if (!isEcatPresent) {
        return "absent";
    }
    switch (ecatStatus & 0x0F) {
        case 0x01: return "init";
        case 0x02: return "preop";
        case 0x03: return "boot";
        case 0x04: return "safeop";
        case 0x08: return "op";
        default: break;
    }
    return "unknown";
}

bool isReservedStart(const char* line) {
    return line[0] == '#' || startsWithIgnoreCase(line, "OK") || startsWithIgnoreCase(line, "ERR");
}

}  // namespace serial_proto
