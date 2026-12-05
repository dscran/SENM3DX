// Serial protocol requests (spec: serial-interface "Line framing"; design S1, S5).
// Pure: turns received characters into lines and lines into tagged requests.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace serial_proto {

constexpr size_t kMaxLineLength = 255;

// Error codes of `ERR <code>` lines (design S5).
enum class Error : uint8_t {
    kNone,
    kUnknownCommand,
    kInvalidArgument,
    kLineTooLong,
    kBusy,
    kAborted,
    kNotOperational,
    kSensorLost,
    kStateChanged,
    kCommandFailed,
    kQueueFull,
};

const char* errorCode(Error error);  // e.g. "unknown_command"

// Collects characters into LF-terminated lines; CR is ignored. A line longer than
// kMaxLineLength is discarded up to its LF and reported once as kTooLong.
class LineAssembler {
public:
    enum class Event : uint8_t { kNone, kLine, kTooLong };

    Event feed(char c);
    const char* line() const { return buffer_; }  // after kLine, NUL-terminated

private:
    char buffer_[kMaxLineLength + 1] = {};
    size_t length_ = 0;
    bool isOverflowed_ = false;
};

enum class Kind : uint8_t {
    kEmpty,  // blank line: no response (host resync)
    kIdn,
    kHelp,
    kStat,
    kMeas,
    kGain,
    kChen,
    kEeprom,
    kCal,
    kAbort,
    kDbgInfo,
    kDbgStats,
    kDbgRaw,
    kDbgButtons,
    kDbgEeprom,
    kDbgFaultFrames,
    kDbgFaultHang,
    kDbgCheck,
    kDbgSuite,
};

enum class CheckId : uint8_t { kB3, kB6, kA1, kA4, kA5, kA7 };
const char* checkName(CheckId id);  // "B3", ...

constexpr uint32_t kMinMeasCount = 1;
constexpr uint32_t kMaxMeasCount = 10000;
constexpr uint32_t kEepromFirst = 0x100;  // datasheet numbering
constexpr uint32_t kEepromEnd = 0x200;    // one past the last address
constexpr uint8_t kMaxGainCode = 3;
constexpr uint8_t kMaxChannelMask = 0x07;

struct Request {
    Kind kind;
    uint16_t count;    // MEAS?
    uint8_t axis;      // GAIN: 0 X, 1 Y, 2 Z
    uint8_t value;     // GAIN: gain code; CHEN: enable mask
    uint16_t address;  // EEPROM?
    uint16_t length;   // EEPROM?
    bool isOn;         // DBG:FAULT FRAMES ON|OFF
    CheckId check;     // DBG:CHECK
    bool isTight;      // DBG:CHECK, DBG:SUITE
};

struct ParseResult {
    Error error;  // kNone, kUnknownCommand or kInvalidArgument
    Request request;
};

// `allowDebug`: accept `DBG:` verbs; they are unknown commands without it and always
// without SENM3DX_DEBUG (the release build has no DBG: parser at all).
ParseResult parse(const char* line, bool allowDebug);

// True if `line` starts with ABORT (the only request accepted while another runs).
bool isAbort(const char* line);

}  // namespace serial_proto
