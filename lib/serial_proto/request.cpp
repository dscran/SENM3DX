#include "request.h"

#include <string.h>

namespace serial_proto {
namespace {

constexpr size_t kMaxTokens = 5;  // keyword + up to 3 arguments + one to detect extras

struct Tokens {
    char storage[kMaxLineLength + 1];
    const char* token[kMaxTokens];
    size_t count;
};

bool isSpace(char c) {
    return c == ' ' || c == '\t';
}

char toUpper(char c) {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

bool equalsIgnoreCase(const char* text, const char* keyword) {
    for (; *text != '\0' && *keyword != '\0'; ++text, ++keyword) {
        if (toUpper(*text) != *keyword) {
            return false;
        }
    }
    return *text == '\0' && *keyword == '\0';
}

// Splits on spaces/tabs; tokens beyond kMaxTokens are dropped, but `count` then equals
// kMaxTokens, which every command rejects as too many arguments.
void tokenize(const char* line, Tokens& tokens) {
    strncpy(tokens.storage, line, kMaxLineLength);
    tokens.storage[kMaxLineLength] = '\0';
    tokens.count = 0;
    char* p = tokens.storage;
    while (*p != '\0' && tokens.count < kMaxTokens) {
        while (isSpace(*p)) {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        tokens.token[tokens.count++] = p;
        while (*p != '\0' && !isSpace(*p)) {
            ++p;
        }
    }
}

int digitValue(char c, uint32_t base) {
    const char upper = toUpper(c);
    int value = -1;
    if (upper >= '0' && upper <= '9') {
        value = upper - '0';
    } else if (upper >= 'A' && upper <= 'F') {
        value = upper - 'A' + 10;
    }
    return value >= 0 && static_cast<uint32_t>(value) < base ? value : -1;
}

// Decimal or 0x hexadecimal, no sign, no overflow.
bool parseNumber(const char* text, uint32_t& value) {
    uint32_t base = 10;
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        text += 2;
    }
    if (*text == '\0') {
        return false;
    }
    uint64_t result = 0;
    for (; *text != '\0'; ++text) {
        const int digit = digitValue(*text, base);
        if (digit < 0) {
            return false;
        }
        result = result * base + static_cast<uint32_t>(digit);
        if (result > UINT32_MAX) {
            return false;
        }
    }
    value = static_cast<uint32_t>(result);
    return true;
}

bool parseRange(const char* text, uint32_t min, uint32_t max, uint32_t& value) {
    return parseNumber(text, value) && value >= min && value <= max;
}

bool parseAxis(const char* text, uint8_t& axis) {
    const char* const names[] = {"X", "Y", "Z"};
    for (uint8_t i = 0; i < 3; ++i) {
        if (equalsIgnoreCase(text, names[i])) {
            axis = i;
            return true;
        }
    }
    return false;
}

ParseResult ok(Request request) {
    return {Error::kNone, request};
}

ParseResult invalid() {
    return {Error::kInvalidArgument, {}};
}

ParseResult unknown() {
    return {Error::kUnknownCommand, {}};
}

ParseResult withoutArguments(const Tokens& tokens, Kind kind) {
    return tokens.count == 1 ? ok({kind, 0, 0, 0, 0, 0, false, CheckId::kB3, false}) : invalid();
}

ParseResult parseMeas(const Tokens& tokens) {
    uint32_t count = 0;
    if (tokens.count != 2 || !parseRange(tokens.token[1], kMinMeasCount, kMaxMeasCount, count)) {
        return invalid();
    }
    Request request{};
    request.kind = Kind::kMeas;
    request.count = static_cast<uint16_t>(count);
    return ok(request);
}

ParseResult parseGain(const Tokens& tokens) {
    Request request{};
    uint32_t code = 0;
    if (tokens.count != 3 || !parseAxis(tokens.token[1], request.axis) ||
        !parseRange(tokens.token[2], 0, kMaxGainCode, code)) {
        return invalid();
    }
    request.kind = Kind::kGain;
    request.value = static_cast<uint8_t>(code);
    return ok(request);
}

ParseResult parseChen(const Tokens& tokens) {
    uint32_t mask = 0;
    if (tokens.count != 2 || !parseRange(tokens.token[1], 0, kMaxChannelMask, mask)) {
        return invalid();
    }
    Request request{};
    request.kind = Kind::kChen;
    request.value = static_cast<uint8_t>(mask);
    return ok(request);
}

ParseResult parseEeprom(const Tokens& tokens) {
    uint32_t address = 0;
    uint32_t length = 0;
    if (tokens.count != 3 || !parseRange(tokens.token[1], kEepromFirst, kEepromEnd - 1, address) ||
        !parseRange(tokens.token[2], 1, kEepromEnd - kEepromFirst, length) || address + length > kEepromEnd) {
        return invalid();
    }
    Request request{};
    request.kind = Kind::kEeprom;
    request.address = static_cast<uint16_t>(address);
    request.length = static_cast<uint16_t>(length);
    return ok(request);
}

#ifdef SENM3DX_DEBUG
bool parseCheckId(const char* text, CheckId& id) {
    const CheckId ids[] = {CheckId::kB3, CheckId::kB6, CheckId::kA1, CheckId::kA4, CheckId::kA5, CheckId::kA7};
    for (CheckId candidate : ids) {
        if (equalsIgnoreCase(text, checkName(candidate))) {
            id = candidate;
            return true;
        }
    }
    return false;
}

// Optional trailing TIGHT at `index`.
bool parseTight(const Tokens& tokens, size_t index, bool& isTight) {
    isTight = false;
    if (tokens.count == index) {
        return true;
    }
    if (tokens.count == index + 1 && equalsIgnoreCase(tokens.token[index], "TIGHT")) {
        isTight = true;
        return true;
    }
    return false;
}

ParseResult parseDbgCheck(const Tokens& tokens) {
    Request request{};
    if (tokens.count < 2 || !parseCheckId(tokens.token[1], request.check) ||
        !parseTight(tokens, 2, request.isTight)) {
        return invalid();
    }
    request.kind = Kind::kDbgCheck;
    return ok(request);
}

ParseResult parseDbgSuite(const Tokens& tokens) {
    Request request{};
    if (!parseTight(tokens, 1, request.isTight)) {
        return invalid();
    }
    request.kind = Kind::kDbgSuite;
    return ok(request);
}

ParseResult parseDbgFault(const Tokens& tokens) {
    Request request{};
    if (tokens.count == 2 && equalsIgnoreCase(tokens.token[1], "HANG")) {
        request.kind = Kind::kDbgFaultHang;
        return ok(request);
    }
    if (tokens.count != 3 || !equalsIgnoreCase(tokens.token[1], "FRAMES")) {
        return invalid();
    }
    if (equalsIgnoreCase(tokens.token[2], "ON")) {
        request.isOn = true;
    } else if (!equalsIgnoreCase(tokens.token[2], "OFF")) {
        return invalid();
    }
    request.kind = Kind::kDbgFaultFrames;
    return ok(request);
}

ParseResult parseDebug(const Tokens& tokens) {
    const char* keyword = tokens.token[0];
    if (equalsIgnoreCase(keyword, "DBG:INFO")) return withoutArguments(tokens, Kind::kDbgInfo);
    if (equalsIgnoreCase(keyword, "DBG:STATS")) return withoutArguments(tokens, Kind::kDbgStats);
    if (equalsIgnoreCase(keyword, "DBG:RAW")) return withoutArguments(tokens, Kind::kDbgRaw);
    if (equalsIgnoreCase(keyword, "DBG:BUTTONS")) return withoutArguments(tokens, Kind::kDbgButtons);
    if (equalsIgnoreCase(keyword, "DBG:EEPROM")) return withoutArguments(tokens, Kind::kDbgEeprom);
    if (equalsIgnoreCase(keyword, "DBG:FAULT")) return parseDbgFault(tokens);
    if (equalsIgnoreCase(keyword, "DBG:CHECK")) return parseDbgCheck(tokens);
    if (equalsIgnoreCase(keyword, "DBG:SUITE")) return parseDbgSuite(tokens);
    return unknown();
}

#endif  // SENM3DX_DEBUG

bool hasDebugPrefix(const char* keyword) {
    const char prefix[] = "DBG:";
    for (size_t i = 0; i < sizeof(prefix) - 1; ++i) {
        if (toUpper(keyword[i]) != prefix[i]) {
            return false;
        }
    }
    return true;
}

}  // namespace

const char* errorCode(Error error) {
    switch (error) {
        case Error::kNone: return "none";
        case Error::kUnknownCommand: return "unknown_command";
        case Error::kInvalidArgument: return "invalid_argument";
        case Error::kLineTooLong: return "line_too_long";
        case Error::kBusy: return "busy";
        case Error::kAborted: return "aborted";
        case Error::kNotOperational: return "not_operational";
        case Error::kSensorLost: return "sensor_lost";
        case Error::kStateChanged: return "state_changed";
        case Error::kCommandFailed: return "command_failed";
        case Error::kQueueFull: return "queue_full";
    }
    return "?";
}

const char* checkName(CheckId id) {
    switch (id) {
        case CheckId::kB3: return "B3";
        case CheckId::kB6: return "B6";
        case CheckId::kA1: return "A1";
        case CheckId::kA4: return "A4";
        case CheckId::kA5: return "A5";
        case CheckId::kA7: return "A7";
    }
    return "?";
}

LineAssembler::Event LineAssembler::feed(char c) {
    if (c == '\r' || c == '\0') {
        return Event::kNone;
    }
    if (c == '\n') {
        const bool wasOverflowed = isOverflowed_;
        buffer_[wasOverflowed ? 0 : length_] = '\0';
        length_ = 0;
        isOverflowed_ = false;
        return wasOverflowed ? Event::kTooLong : Event::kLine;
    }
    if (length_ == kMaxLineLength) {
        isOverflowed_ = true;
        return Event::kNone;
    }
    if (!isOverflowed_) {
        buffer_[length_++] = c;
    }
    return Event::kNone;
}

ParseResult parse(const char* line, bool allowDebug) {
    Tokens tokens{};
    tokenize(line, tokens);
    if (tokens.count == 0) {
        return ok({});  // Kind::kEmpty
    }
    const char* keyword = tokens.token[0];
    if (hasDebugPrefix(keyword)) {
#ifdef SENM3DX_DEBUG
        return allowDebug ? parseDebug(tokens) : unknown();
#else
        (void)allowDebug;
        return unknown();  // DBG: verbs exist only in the debug build
#endif
    }
    if (equalsIgnoreCase(keyword, "*IDN?")) return withoutArguments(tokens, Kind::kIdn);
    if (equalsIgnoreCase(keyword, "HELP?")) return withoutArguments(tokens, Kind::kHelp);
    if (equalsIgnoreCase(keyword, "STAT?")) return withoutArguments(tokens, Kind::kStat);
    if (equalsIgnoreCase(keyword, "MEAS?")) return parseMeas(tokens);
    if (equalsIgnoreCase(keyword, "GAIN")) return parseGain(tokens);
    if (equalsIgnoreCase(keyword, "CHEN")) return parseChen(tokens);
    if (equalsIgnoreCase(keyword, "EEPROM?")) return parseEeprom(tokens);
    if (equalsIgnoreCase(keyword, "CAL?")) return withoutArguments(tokens, Kind::kCal);
    if (equalsIgnoreCase(keyword, "ABORT")) return withoutArguments(tokens, Kind::kAbort);
    return unknown();
}

bool isAbort(const char* line) {
    const ParseResult result = parse(line, false);
    return result.error == Error::kNone && result.request.kind == Kind::kAbort;
}

}  // namespace serial_proto
