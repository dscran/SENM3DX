#include "serial_port.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef SENM3DX_INTR_DUMP
#include <esp_intr_alloc.h>
#endif

#include "app.h"
#include "arbiter.h"
#include "calblock.h"
#include "debug_ring.h"
#include "debug_verbs.h"
#include "format.h"
#include "fw_version.h"
#include "measure.h"
#include "request.h"
#include "reset_reason.h"
#include "service.h"

namespace serial_port {
namespace {

using serial_proto::Error;
using serial_proto::Kind;
using serial_proto::LineWriter;

#ifdef SENM3DX_DEBUG
constexpr bool kAllowDebug = true;
#else
constexpr bool kAllowDebug = false;
#endif

constexpr size_t kOutboxBytes = 4096;
constexpr size_t kMaxLogLine = 160;
constexpr int kMaxLogRecordsPerPoll = 4;
constexpr uint16_t kCalLength = calblock::kBlockLengthV1;

// --- output ---

char outbox[kOutboxBytes];
size_t outboxHead = 0;  // next byte to send
size_t outboxSize = 0;  // bytes pending
uint32_t droppedLogs = 0;

size_t outboxFree() {
    return kOutboxBytes - outboxSize;
}

// Sends pending outbox bytes; without `isBlocking` only as many as the TX buffer takes now.
void drainOutbox(bool isBlocking) {
    while (outboxSize > 0) {
        const size_t contiguous = outboxHead + outboxSize <= kOutboxBytes ? outboxSize : kOutboxBytes - outboxHead;
        size_t count = contiguous;
        if (!isBlocking) {
            const int room = Serial.availableForWrite();
            count = room > 0 ? (static_cast<size_t>(room) < contiguous ? static_cast<size_t>(room) : contiguous) : 0;
        }
        if (count == 0) {
            return;
        }
        Serial.write(reinterpret_cast<const uint8_t*>(&outbox[outboxHead]), count);
        outboxHead = (outboxHead + count) % kOutboxBytes;
        outboxSize -= count;
    }
}

void pushOutbox(const char* text, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        outbox[(outboxHead + outboxSize) % kOutboxBytes] = text[i];
        ++outboxSize;
    }
}

// Response lines are never dropped: if the outbox is full, it is drained (blocking) first.
void writeResponseLine(const char* prefix, const char* line) {
    const size_t prefixLength = strlen(prefix);
    const size_t length = strlen(line);
    if (outboxFree() < prefixLength + length + 1) {
        drainOutbox(true);
    }
    if (prefixLength + length + 1 > kOutboxBytes) {
        Serial.print(prefix);
        Serial.println(line);
        return;
    }
    pushOutbox(prefix, prefixLength);
    pushOutbox(line, length);
    pushOutbox("\n", 1);
}

void writeLogLine(const char* text) {
    const size_t length = strlen(text) + 3;  // "# " + text + "\n"
    const int room = Serial.availableForWrite();
    const bool hasRoom = room >= 0 && static_cast<size_t>(room) >= length + kLogReserveBytes;
    if (outboxSize > 0 || !hasRoom) {
        ++droppedLogs;
        return;
    }
    Serial.print("# ");
    Serial.println(text);
}

// --- running request ---

enum class Running : uint8_t { kNone, kService, kCommand, kDebug };

struct Pending {
    Running running;
    Kind kind;
    uint8_t tag;
};

serial_proto::LineAssembler assembler;
Pending pending{Running::kNone, Kind::kEmpty, 0};
uint8_t nextTag = 0;
ui::Snapshot snapshot{};
service::Result result{};  // static: too large for the UI task stack
char lineBuffer[kMaxResponseLine];

void peekSnapshot() {
    xQueuePeek(app::snapshotQueue, &snapshot, 0);
}

LineWriter lineWriter() {
    return LineWriter(lineBuffer, sizeof(lineBuffer));
}

void addChannelState(LineWriter& writer, const senm3dx::ChannelState& state) {
    writer.list("gain", state.gain, senm3dx::kNumAxes).uintValue("chen", state.enableMask);
}

bool sendService(const service::Request& request) {
    return xQueueSend(app::serviceRequestQueue, &request, 0) == pdTRUE;
}

void startService(Kind kind, service::RequestKind requestKind, uint16_t count, uint16_t address,
                  uint16_t length) {
    const uint8_t tag = ++nextTag;
    if (!sendService({requestKind, tag, count, address, length})) {
        writeErr(Error::kQueueFull);
        return;
    }
    pending = {Running::kService, kind, tag};
}

void startCommand(const serial_proto::Request& request) {
    const uint8_t tag = ++nextTag;
    const arbiter::Command command = request.kind == Kind::kGain
                                         ? arbiter::serialGain(tag, request.axis, request.value)
                                         : arbiter::serialChannelEnable(tag, request.value);
    if (xQueueSend(app::commandQueue, &command, 0) != pdTRUE) {
        writeErr(Error::kQueueFull);
        return;
    }
    pending = {Running::kCommand, request.kind, tag};
}

// --- immediate responses ---

void respondIdentification() {
    peekSnapshot();
    LineWriter writer = lineWriter();
    serial_proto::startOk(writer);
    addIdentification(writer, snapshot);
    writeTerminal(writer.line());
}

void respondHelp() {
    static const char* const kLines[] = {
        "*IDN?                 model, firmware version, chip ID",
        "HELP?                 this list",
        "STAT?                 link, gains, channels, calibration, EtherCAT, counters",
        "MEAS? <n>             mean and std of the next n samples (1-10000)",
        "GAIN <X|Y|Z> <code>   gain code 0 G3000, 1 G1500, 2 G150, 3 G15",
        "CHEN <mask>           channel enable, bit0 X, bit1 Y, bit2 Z (0-7)",
        "EEPROM? <addr> <len>  read sensor EEPROM, 0x100-0x1FF",
        "CAL?                  calibration block bytes and status",
        "ABORT                 end the running request",
    };
    for (const char* line : kLines) {
        writeData(line);
    }
#ifdef SENM3DX_DEBUG
    debug_verbs::writeHelp();
#endif
    writeOk();
}

void respondStatus(const UiAccess& ui) {
    peekSnapshot();
    LineWriter writer = lineWriter();
    serial_proto::startOk(writer).string("link", ui::linkStateLabel(snapshot.linkState));
    addChannelState(writer, snapshot.state);
    writer.string("cal", ui::calStatusLabel(snapshot.calStatus));
    if (snapshot.calStatus == calblock::Status::kValid) {
        char date[12];
        ui::formatDate(date, sizeof(date), snapshot.calDateDays);
        writer.string("cal_date", date);
    }
    writer.string("asic_eeprom", snapshot.isAsicEepromInvalid ? "invalid" : "ok")
        .hex8("status", snapshot.raw.status)
        .string("ecat", serial_proto::ecatStateToken(snapshot.isEcatPresent, snapshot.ecatStatus))
        .hex8("flags", snapshot.deviceFlags)
        .uintValue("samples", snapshot.sampleCount)
        .uintValue("overruns", snapshot.overruns.operational)
        .uintValue("overruns_startup", snapshot.overruns.startup)
        .uintValue("dropped_cmd", ui.droppedCommands)
        .uintValue("dropped_log", droppedLogs);
    writeTerminal(writer.line());
}

// --- responses from service results ---

void addChannelStats(LineWriter& writer, const char* name, const char* unit, const conversion::ChannelStats& stats,
                     int decimals) {
    char key[16];
    snprintf(key, sizeof(key), "%s_%s", name, unit);
    writer.number(key, stats.mean, decimals);
    snprintf(key, sizeof(key), "%s_%s_std", name, unit);
    writer.number(key, stats.std, decimals);
    snprintf(key, sizeof(key), "%s_raw", name);
    writer.number(key, stats.meanRaw, 2);
    snprintf(key, sizeof(key), "%s_raw_std", name);
    writer.number(key, stats.stdRaw, 2);
}

void respondMeasurement(const conversion::MeasureResult& measure) {
    LineWriter writer = lineWriter();
    switch (measure.end) {
        case conversion::MeasureEnd::kDone: break;
        case conversion::MeasureEnd::kStateChanged: writeErr(Error::kStateChanged); return;
        case conversion::MeasureEnd::kNotOperational: writeErr(Error::kNotOperational); return;
        case conversion::MeasureEnd::kSensorLost:
            serial_proto::startErr(writer, Error::kSensorLost).uintValue("n", measure.n);
            writeTerminal(writer.line());
            return;
        case conversion::MeasureEnd::kRunning:
        case conversion::MeasureEnd::kCancelled: writeErr(Error::kAborted); return;
    }
    const conversion::MeasureStats stats = conversion::statistics(measure);
    serial_proto::startOk(writer).uintValue("n", measure.n).uintValue("valid", measure.valid);
    addChannelState(writer, measure.state);
    writer.string("cal", ui::calStatusLabel(measure.coefficients.calStatus));
    const char* const names[] = {"x", "y", "z"};
    for (size_t axis = 0; axis < senm3dx::kNumAxes; ++axis) {
        addChannelStats(writer, names[axis], "mt", stats.channel[axis], 5);
    }
    addChannelStats(writer, "t", "c", stats.channel[conversion::kTemperatureChannel], 3);
    writer.uintValue("ox", measure.overrange[0]).uintValue("oy", measure.overrange[1]).uintValue("oz", measure.overrange[2]);
    writeTerminal(writer.line());
}

void respondCommand(const service::Result& command) {
    LineWriter writer = lineWriter();
    switch (command.commandFailure) {
        case arbiter::Failure::kNone: serial_proto::startOk(writer); break;
        case arbiter::Failure::kFailed: serial_proto::startErr(writer, Error::kCommandFailed); break;
        case arbiter::Failure::kNotOperational: writeErr(Error::kNotOperational); return;
        case arbiter::Failure::kInvalid: writeErr(Error::kInvalidArgument); return;
    }
    addChannelState(writer, command.state);
    writeTerminal(writer.line());
}

// False (and the error written) if the EEPROM read did not complete.
bool checkEepromRead(const service::Result& eeprom) {
    using Failure = senm3dx::EepromReader::Failure;
    LineWriter writer = lineWriter();
    switch (eeprom.eepromFailure) {
        case Failure::kNone: return true;
        case Failure::kNotOperational: writeErr(Error::kNotOperational); return false;
        case Failure::kNoAck: serial_proto::startErr(writer, Error::kCommandFailed).string("reason", "no_ack"); break;
        case Failure::kBusyTimeout:
            serial_proto::startErr(writer, Error::kCommandFailed).string("reason", "busy_timeout");
            break;
    }
    writeTerminal(writer.line());
    return false;
}

void respondEeprom(const service::Result& eeprom) {
    const uint8_t sum = senm3dx::byteSum(eeprom.bytes, eeprom.length);
    LineWriter writer = lineWriter();
    serial_proto::startOk(writer)
        .hex16("addr", eeprom.address)
        .uintValue("len", eeprom.length)
        .hexBytes("data", eeprom.bytes, eeprom.length)
        .hexBytes("sum", &sum, 1);
    writeTerminal(writer.line());
}

void respondCalibration(const service::Result& eeprom) {
    peekSnapshot();
    LineWriter writer = lineWriter();
    serial_proto::startOk(writer).string("status", ui::calStatusLabel(snapshot.calStatus));
    if (snapshot.calStatus == calblock::Status::kValid) {
        char date[12];
        ui::formatDate(date, sizeof(date), snapshot.calDateDays);
        writer.string("date", date);
    }
    writer.hexBytes("block", eeprom.bytes, eeprom.length);
    writeTerminal(writer.line());
}

// `requestKind`: the request the result answers (it selects the EEPROM response format).
void respondToResult(Kind requestKind) {
    switch (result.kind) {
        case service::ResultKind::kCommand: respondCommand(result); return;
        case service::ResultKind::kMeasure: respondMeasurement(result.measure); return;
        case service::ResultKind::kEeprom: break;
    }
    if (!checkEepromRead(result)) {
        return;
    }
    switch (requestKind) {
        case Kind::kCal: respondCalibration(result); break;
#ifdef SENM3DX_DEBUG
        case Kind::kDbgEeprom:
            debug_verbs::writeEepromTable(result.bytes);
            writeOk();
            break;
#endif
        default: respondEeprom(result); break;
    }
}

void pollResults() {
    while (xQueueReceive(app::serviceResultQueue, &result, 0) == pdTRUE) {
        const bool isAwaited = (pending.running == Running::kService || pending.running == Running::kCommand) &&
                               result.tag == pending.tag;
        if (!isAwaited) {
            continue;  // late result of an aborted request
        }
        pending.running = Running::kNone;
        respondToResult(pending.kind);
    }
}

// --- dispatch ---

void startRequest(const serial_proto::Request& request, UiAccess& ui) {
    switch (request.kind) {
        case Kind::kEmpty: return;
        case Kind::kIdn: respondIdentification(); return;
        case Kind::kHelp: respondHelp(); return;
        case Kind::kStat: respondStatus(ui); return;
        case Kind::kAbort: writeOk(); return;
        case Kind::kMeas: startService(request.kind, service::RequestKind::kMeasure, request.count, 0, 0); return;
        case Kind::kGain:
        case Kind::kChen: startCommand(request); return;
        case Kind::kEeprom:
            startService(request.kind, service::RequestKind::kReadEeprom, 0, request.address, request.length);
            return;
        case Kind::kCal:
            startService(request.kind, service::RequestKind::kReadEeprom, 0, calblock::kEepromAddress, kCalLength);
            return;
        case Kind::kDbgEeprom:
            startService(request.kind, service::RequestKind::kReadEeprom, 0, senm3dx::kEepromFirstAddress,
                         senm3dx::kEepromSize);
            return;
        default: break;
    }
#ifdef SENM3DX_DEBUG
    if (debug_verbs::start(request, ui)) {
        pending = {Running::kDebug, request.kind, 0};
    }
#else
    writeErr(Error::kUnknownCommand);  // not reached: the release parser rejects DBG: verbs
#endif
}

// ABORT while a request runs: the request answers `ERR aborted`, then ABORT answers `OK`.
void abortRunning(UiAccess& ui) {
    if (pending.running == Running::kService || pending.running == Running::kCommand) {
        sendService({service::RequestKind::kCancel, pending.tag, 0, 0, 0});
    }
#ifdef SENM3DX_DEBUG
    if (pending.running == Running::kDebug) {
        debug_verbs::abort(ui);
    }
#else
    (void)ui;
#endif
    pending.running = Running::kNone;
    writeErr(Error::kAborted);
    writeOk();
}

void onLine(const char* line, UiAccess& ui) {
    if (pending.running != Running::kNone) {
        if (serial_proto::isAbort(line)) {
            abortRunning(ui);
        } else if (line[strspn(line, " \t")] != '\0') {
            writeErr(Error::kBusy);
        }
        return;
    }
    const serial_proto::ParseResult parsed = serial_proto::parse(line, kAllowDebug);
    if (parsed.error != Error::kNone) {
        writeErr(parsed.error);
        return;
    }
    startRequest(parsed.request, ui);
}

void readInput(UiAccess& ui) {
    while (Serial.available() > 0) {
        switch (assembler.feed(static_cast<char>(Serial.read()))) {
            case serial_proto::LineAssembler::Event::kLine: onLine(assembler.line(), ui); break;
            case serial_proto::LineAssembler::Event::kTooLong: writeErr(Error::kLineTooLong); break;
            case serial_proto::LineAssembler::Event::kNone: break;
        }
    }
}

// --- debug ring as `#` lines ---

void logRawFrame(const debug::Record& record) {
    const size_t length = debug::frameLength(record.a);
    const size_t offset = debug::frameOffset(record.a);
    char bytes[3 * debug::kRawBytesPerRecord + 1] = "";
    for (size_t i = 0; i < debug::kRawBytesPerRecord && offset + i < length; ++i) {
        snprintf(bytes + 3 * i, 4, " %02X", debug::unpackByte(i < 4 ? record.b : record.c, i % 4));
    }
    log("[%lu] raw frame %u [%u..]:%s", static_cast<unsigned long>(record.sampleCounter),
        static_cast<unsigned>(debug::frameKind(record.a)), static_cast<unsigned>(offset), bytes);
}

void logDebugRecord(const debug::Record& record) {
    const unsigned long sample = static_cast<unsigned long>(record.sampleCounter);
    switch (record.event) {
        case debug::Event::kRawFrame:
#ifdef SENM3DX_DEBUG
            if (debug_verbs::isCollectingRawFrames()) {
                debug_verbs::onRawFrame(record);
                return;
            }
#endif
            logRawFrame(record);
            return;
        case debug::Event::kLinkState:
            log("[%lu] sensor %s (last failure: %s)", sample,
                ui::linkStateLabel(static_cast<senm3dx::LinkState>(record.a)),
                ui::linkFailureLabel(static_cast<senm3dx::LinkFailure>(record.b)));
            return;
        default: break;
    }
    log("[%lu] event %u: %ld %ld %ld desc=\"%s\"", sample, static_cast<unsigned>(record.event),
        static_cast<long>(record.a), static_cast<long>(record.b), static_cast<long>(record.c),
        debug::eventDescription(record.event));
}

void drainDebugRing() {
    debug::Record record{};
    for (int i = 0; i < kMaxLogRecordsPerPoll && app::debugRing.pop(record); ++i) {
        logDebugRecord(record);
    }
}

}  // namespace

void begin(bool isDisplayPresent, bool isEcatPresent) {
    Serial.setTxBufferSize(kTxBufferBytes);
    Serial.begin(kBaud);
    log("SENM3Dx controller %s, reset reason: %s", FW_VERSION, resetReasonLabel(app::resetReason));
    if (!isDisplayPresent) {
        log("SSD1306 not found");
    }
    if (!isEcatPresent) {
        log("EasyCAT initialisation failed");
    }
#ifdef SENM3DX_INTR_DUMP
    Serial.flush();
    esp_intr_dump(stdout);  // verification only (task 3.1): UART interrupt must be on CPU 0
#endif
}

void poll(UiAccess& ui) {
    readInput(ui);
    pollResults();
#ifdef SENM3DX_DEBUG
    if (pending.running == Running::kDebug && debug_verbs::poll(ui)) {
        pending.running = Running::kNone;
    }
#endif
    drainOutbox(false);
    drainDebugRing();
}

void writeData(const char* line) {
    writeResponseLine(serial_proto::isReservedStart(line) ? " " : "", line);
}

void writeTerminal(const char* line) {
    writeResponseLine("", line);
}

void writeOk() {
    writeTerminal("OK");
}

void writeErr(Error error) {
    char line[32];
    LineWriter writer(line, sizeof(line));
    serial_proto::startErr(writer, error);
    writeTerminal(writer.line());
}

void log(const char* format, ...) {
    char text[kMaxLogLine];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    writeLogLine(text);
}

uint32_t droppedLogLines() {
    return droppedLogs;
}

void flush() {
    drainOutbox(true);
    Serial.flush();
}

void addIdentification(LineWriter& writer, const ui::Snapshot& current) {
    char chipId[16];
    ui::formatChipId(chipId, sizeof(chipId), current.chipId, senm3dx::kChipIdLength);
    writer.string("model", "SENM3DX").string("fw", FW_VERSION).string("chip", chipId);
}

}  // namespace serial_port
