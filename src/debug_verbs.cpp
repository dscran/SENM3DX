#ifdef SENM3DX_DEBUG

#include "debug_verbs.h"

#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "arbiter.h"
#include "checks.h"
#include "debug_stats.h"
#include "ecat_pdo.h"
#include "eeprom_reader.h"
#include "format.h"
#include "fw_version.h"
#include "reset_reason.h"
#include "senm3dx_frame.h"
#include "serial_port.h"
#include "snapshot.h"
#include "ui_task.h"

namespace debug_verbs {
namespace {

using serial_proto::CheckId;
using serial_proto::Kind;
using serial_proto::LineWriter;

constexpr int64_t kRateWindowUs = 10000000;      // A1/A3: 10 s
constexpr int64_t kPageCycleUs = 1000000;        // A3: next page every second, PLOT included
constexpr int64_t kLossTimeoutUs = 1000000;      // A7: sensor must be lost within this
constexpr int64_t kRecoveryTimeoutUs = 3000000;  // A7: and valid again within this
constexpr int64_t kRawTimeoutUs = 500000;        // DBG:RAW: all frame records within this
constexpr int kQueueFloodCommands = 20;          // A5: more than the queue depth (8)
constexpr uint32_t kButtonPolls = 300;           // DBG:BUTTONS: 3 s of 10 ms polls
constexpr uint32_t kButtonReportPolls = 10;      // one line per 100 ms
constexpr size_t kEepromBytesPerLine = 16;

ui::Snapshot snapshot{};
char lineBuffer[serial_port::kMaxResponseLine];

void peekSnapshot() {
    xQueuePeek(app::snapshotQueue, &snapshot, 0);
}

LineWriter lineWriter() {
    return LineWriter(lineBuffer, sizeof(lineBuffer));
}

bool isSensorOperational() {
    return snapshot.linkState == senm3dx::LinkState::kOperational;
}

const char* verdict(bool isPass) {
    return isPass ? "PASS" : "FAIL";
}

// "task watchdog" -> "task_watchdog", so the value stays one token.
void copyToken(char* out, size_t size, const char* text) {
    size_t i = 0;
    for (; text[i] != '\0' && i + 1 < size; ++i) {
        out[i] = text[i] == ' ' ? '_' : text[i];
    }
    out[i] = '\0';
}

// --- suite bookkeeping: every judged check reports here ---

struct Suite {
    bool isActive;
    bool isTight;
    uint8_t step;
    uint32_t pass;
    uint32_t fail;
};
Suite suite{};

LineWriter& startCheckLine(LineWriter& writer, const char* id, bool isPass) {
    return writer.text("CHECK ").text(id).text(" ").text(verdict(isPass));
}

void finishCheckLine(const LineWriter& writer, bool isPass) {
    serial_port::writeData(writer.line());
    if (suite.isActive) {
        ++(isPass ? suite.pass : suite.fail);
    }
}

// --- reports ---

void writeInfo() {
    peekSnapshot();
    char chipId[16];
    ui::formatChipId(chipId, sizeof(chipId), snapshot.chipId, senm3dx::kChipIdLength);
    char reset[24];
    copyToken(reset, sizeof(reset), resetReasonLabel(app::resetReason));
    LineWriter writer = lineWriter();
    writer.string("fw", FW_VERSION).string("reset", reset).string("sensor", ui::linkStateLabel(snapshot.linkState));
    writer.string("chip", chipId);
    serial_port::writeData(writer.line());

    LineWriter cal = lineWriter();
    cal.string("cal", ui::calStatusLabel(snapshot.calStatus));
    if (snapshot.calStatus == calblock::Status::kValid) {
        char date[12];
        ui::formatDate(date, sizeof(date), snapshot.calDateDays);
        cal.string("cal_date", date);
    }
    serial_port::writeData(cal.line());

    namespace frame = senm3dx::frame;
    const uint8_t status = snapshot.raw.status;
    LineWriter asic = lineWriter();
    asic.hex8("status", status)
        .uintValue("checksum_error", (status & frame::kStatusEepromChecksumError) != 0 ? 1 : 0)
        .uintValue("key_invalid", (status & frame::kStatusEepromKeyInvalid) != 0 ? 1 : 0)
        .uintValue("busy", (status & frame::kStatusBusy) != 0 ? 1 : 0)
        .string("asic_eeprom_at_identification", snapshot.isAsicEepromInvalid ? "invalid" : "ok");
    serial_port::writeData(asic.line());

    LineWriter ecat = lineWriter();
    ecat.string("ecat", serial_proto::ecatStateToken(snapshot.isEcatPresent, snapshot.ecatStatus))
        .string("mode", "custom")
        .uintValue("pdo_in", ecat_pdo::kInputSize)
        .uintValue("pdo_out", ecat_pdo::kOutputSize)
        .string("sync", "async")
        .uintValue("serial_core", static_cast<uint32_t>(xPortGetCoreID()));
    serial_port::writeData(ecat.line());
}

void writeTimingRow(const char* name, debug::TimingStat debug::PhaseTimings::*member) {
    const char* const phases[] = {"identifying", "operational"};
    for (size_t phase = 0; phase < debug::kNumPhases; ++phase) {
        const debug::TimingStat& stat = snapshot.counters.timings[phase].*member;
        LineWriter writer = lineWriter();
        writer.string("timing", name)
            .string("phase", phases[phase])
            .uintValue("n", stat.count)
            .uintValue("min_us", stat.minUs)
            .uintValue("mean_us", stat.meanUs())
            .uintValue("max_us", stat.maxUs);
        serial_port::writeData(writer.line());
    }
}

void writeStats(const UiAccess& ui) {
    peekSnapshot();
    writeTimingRow("burst", &debug::PhaseTimings::burst);
    writeTimingRow("eeprom", &debug::PhaseTimings::eepromRead);
    writeTimingRow("maintask", &debug::PhaseTimings::mainTask);
    writeTimingRow("cycle", &debug::PhaseTimings::cycle);
    const debug::Counters& counters = snapshot.counters;

    LineWriter cycles = lineWriter();
    cycles.uintValue("cycle_max_us", snapshot.maxCycleUs)
        .uintValue("cycle_last_us", snapshot.lastCycleUs)
        .uintValue("overruns", snapshot.overruns.operational)
        .uintValue("overruns_startup", snapshot.overruns.startup)
        .uintValue("samples", snapshot.sampleCount);
    serial_port::writeData(cycles.line());

    LineWriter sensor = lineWriter();
    sensor.uintValue("write_frames", counters.writeFrames)
        .uintValue("command_writes", counters.commandWrites)
        .uintValue("gain_changes", counters.gainGap.count)
        .uintValue("gap_last", counters.gainGap.last)
        .uintValue("gap_max", counters.gainGap.max)
        .uintValue("boot_to_op_ms", counters.bootToOpMs);
    serial_port::writeData(sensor.line());

    LineWriter drops = lineWriter();
    drops.uintValue("dropped_cmd", ui.droppedCommands)
        .uintValue("dropped_debug", app::debugRing.dropped())
        .uintValue("dropped_log", serial_port::droppedLogLines())
        .uintValue("renders", ui.renders.count)
        .uintValue("max_render_us", ui.renders.maxUs)
        .uintValue("stack_acq", snapshot.acqStackFreeBytes)
        .uintValue("stack_ui", uxTaskGetStackHighWaterMark(nullptr));
    serial_port::writeData(drops.line());
}

// --- instant checks ---

void checkB6() {
    peekSnapshot();
    const uint32_t writes = snapshot.counters.writeFrames;
    const uint32_t commandWrites = snapshot.counters.commandWrites;
    const bool isPass = checks::isB6Pass(writes, commandWrites);
    LineWriter writer = lineWriter();
    startCheckLine(writer, "B6", isPass)
        .uintValue("write_frames", writes)
        .uintValue("command_writes", commandWrites)
        .string("sensor", ui::linkStateLabel(snapshot.linkState));
    finishCheckLine(writer, isPass);
}

const debug::PhaseTimings& operationalTimings() {
    return snapshot.counters.timings[static_cast<size_t>(debug::Phase::kOperational)];
}

void checkB3(const checks::Thresholds& t) {
    peekSnapshot();
    const debug::TimingStat& burst = operationalTimings().burst;
    const bool isPass = checks::isB3Pass(burst.count, burst.maxUs, t);
    LineWriter writer = lineWriter();
    startCheckLine(writer, "B3", isPass)
        .uintValue("burst_max_us", burst.maxUs)
        .uintValue("limit_us", t.burstMaxUs)
        .uintValue("n", burst.count);
    finishCheckLine(writer, isPass);
}

void checkA4(const checks::Thresholds& t) {
    peekSnapshot();
    const debug::TimingStat& cycle = operationalTimings().cycle;
    const bool isPass = checks::isA4Pass(cycle.count, cycle.maxUs, t);
    LineWriter writer = lineWriter();
    startCheckLine(writer, "A4", isPass)
        .uintValue("cycle_max_us", cycle.maxUs)
        .uintValue("limit_us", t.cycleMaxUs)
        .uintValue("n", cycle.count)
        .uintValue("maintask_max_us", operationalTimings().mainTask.maxUs);
    finishCheckLine(writer, isPass);
}

void checkA5(UiAccess& ui) {
    const uint32_t before = ui.droppedCommands;
    arbiter::Command noOp{};  // panel kSet with nothing selected: completes without a write
    noOp.source = arbiter::Source::kPanel;
    for (int i = 0; i < kQueueFloodCommands; ++i) {
        if (xQueueSend(app::commandQueue, &noOp, 0) != pdTRUE) {
            ++ui.droppedCommands;
        }
    }
    const bool isPass = checks::isA5Pass(before, ui.droppedCommands);
    LineWriter writer = lineWriter();
    startCheckLine(writer, "A5", isPass).uintValue("dropped_before", before).uintValue("dropped_after", ui.droppedCommands);
    finishCheckLine(writer, isPass);
}

// --- timed checks (A1/A3, A7), advanced at every poll ---

enum class Timed : uint8_t { kNone, kRate, kLoss };
Timed timed = Timed::kNone;
bool isTimedTight = false;

struct RateCheck {
    int64_t startUs;
    int64_t nextPageUs;
    uint32_t startSamples;
    uint32_t startOverruns;
    uint32_t startRenders;
    ui::Page startPage;
};
RateCheck rate{};

struct LossCheck {
    int64_t deadlineUs;
    bool isLost;
    debug::LinkTrace start;
};
LossCheck loss{};

void restorePage(UiAccess& ui) {
    while (ui.panel.page() != rate.startPage) {
        ui.panel.onPageButton();
    }
}

void failNotOperational(const char* id) {
    LineWriter writer = lineWriter();
    startCheckLine(writer, id, false).string("reason", "sensor_not_operational").string(
        "sensor", ui::linkStateLabel(snapshot.linkState));
    finishCheckLine(writer, false);
}

// False if the check could not start (a FAIL line was written instead).
bool startTimed(CheckId id, UiAccess& ui, bool isTight) {
    peekSnapshot();
    const char* name = serial_proto::checkName(id);
    if (!isSensorOperational()) {
        failNotOperational(name);
        if (id == CheckId::kA1) {
            failNotOperational("A3");
        }
        return false;
    }
    isTimedTight = isTight;
    const int64_t now = esp_timer_get_time();
    if (id == CheckId::kA1) {
        rate = {now, now + kPageCycleUs, snapshot.sampleCount, snapshot.overruns.total(), ui.renders.count,
                ui.panel.page()};
        ui.renders.maxUs = 0;  // max_render_us covers this window only
        timed = Timed::kRate;
    } else {
        loss = {now + kLossTimeoutUs, false, snapshot.counters.link};
        app::injectImplausibleFrames.store(true);
        timed = Timed::kLoss;
    }
    return true;
}

void finishRate(UiAccess& ui, int64_t now) {
    peekSnapshot();
    const checks::Thresholds& t = checks::thresholds(isTimedTight);
    const uint32_t windowUs = static_cast<uint32_t>(now - rate.startUs);
    const uint32_t samples = snapshot.sampleCount - rate.startSamples;
    const uint32_t overruns = snapshot.overruns.total() - rate.startOverruns;  // any phase in the window
    const uint32_t renders = ui.renders.count - rate.startRenders;
    const uint32_t deciHz = checks::renderDeciHz(renders, windowUs);

    const bool isRatePass = checks::isA1Pass(samples, windowUs, overruns, t);
    LineWriter a1 = lineWriter();
    startCheckLine(a1, "A1", isRatePass)
        .uintValue("samples", samples)
        .uintValue("expected", checks::expectedSamples(windowUs))
        .uintValue("tolerance", t.rateTolerance)
        .uintValue("window_us", windowUs)
        .uintValue("overruns", overruns);
    finishCheckLine(a1, isRatePass);

    const bool isDisplayPass = checks::isA3Pass(renders, windowUs, overruns);
    char hz[12];
    snprintf(hz, sizeof(hz), "%lu.%lu", static_cast<unsigned long>(deciHz / 10), static_cast<unsigned long>(deciHz % 10));
    LineWriter a3 = lineWriter();
    startCheckLine(a3, "A3", isDisplayPass)
        .uintValue("renders", renders)
        .string("render_hz", hz)
        .uintValue("max_render_us", ui.renders.maxUs)
        .uintValue("overruns", overruns);
    finishCheckLine(a3, isDisplayPass);
    restorePage(ui);
}

bool advanceRate(UiAccess& ui) {
    const int64_t now = esp_timer_get_time();
    if (now - rate.startUs >= kRateWindowUs) {
        finishRate(ui, now);
        return true;
    }
    if (now >= rate.nextPageUs) {
        ui.panel.onPageButton();
        rate.nextPageUs += kPageCycleUs;
    }
    return false;
}

void writeLossFail(const char* reason) {
    LineWriter writer = lineWriter();
    startCheckLine(writer, "A7", false).string("reason", reason).string("sensor", ui::linkStateLabel(snapshot.linkState));
    finishCheckLine(writer, false);
}

// Lost after exactly N implausible samples; re-identified (chip ID and calibration read in
// the identifying state) before the first valid sample.
void finishLoss() {
    const checks::Thresholds& t = checks::thresholds(isTimedTight);
    const debug::LinkTrace& trace = snapshot.counters.link;
    const uint32_t lostAfter = trace.lostSample - trace.injectSample + 1;
    const bool isReidentified = trace.identifyingSample > trace.lostSample &&
                                trace.operationalSample > trace.identifyingSample &&
                                trace.firstValidSample >= trace.operationalSample;
    const bool isPass = checks::isA7Pass(lostAfter, isReidentified, t);
    LineWriter writer = lineWriter();
    startCheckLine(writer, "A7", isPass)
        .uintValue("lost_after", lostAfter)
        .uintValue("expected", t.lostAfterSamples)
        .uintValue("reprobe_after", trace.identifyingSample - trace.lostSample)
        .uintValue("identify_cycles", trace.operationalSample - trace.identifyingSample)
        .uintValue("valid_after", trace.firstValidSample - trace.operationalSample)
        .string("cal", ui::calStatusLabel(snapshot.calStatus));
    finishCheckLine(writer, isPass);
}

bool advanceLoss() {
    peekSnapshot();
    const int64_t now = esp_timer_get_time();
    const debug::LinkTrace& trace = snapshot.counters.link;
    if (!loss.isLost) {
        if (trace.lostSample != loss.start.lostSample) {
            loss.isLost = true;
            loss.deadlineUs = now + kRecoveryTimeoutUs;
            app::injectImplausibleFrames.store(false);  // let the sensor recover
            return false;
        }
        if (now > loss.deadlineUs) {
            app::injectImplausibleFrames.store(false);
            writeLossFail("not_lost");
            return true;
        }
        return false;
    }
    if (trace.firstValidSample != loss.start.firstValidSample && trace.firstValidSample > trace.lostSample) {
        finishLoss();
        return true;
    }
    if (now > loss.deadlineUs) {
        writeLossFail("no_recovery");
        return true;
    }
    return false;
}

// True when the running timed check has written its result.
bool advanceTimed(UiAccess& ui) {
    bool isDone = true;
    switch (timed) {
        case Timed::kRate: isDone = advanceRate(ui); break;
        case Timed::kLoss: isDone = advanceLoss(); break;
        case Timed::kNone: break;
    }
    if (isDone) {
        timed = Timed::kNone;
    }
    return isDone;
}

// False if the check finished at once (instant check, or a timed one that could not start).
bool startCheck(CheckId id, UiAccess& ui, bool isTight) {
    const checks::Thresholds& t = checks::thresholds(isTight);
    switch (id) {
        case CheckId::kB6: checkB6(); return false;
        case CheckId::kB3: checkB3(t); return false;
        case CheckId::kA4: checkA4(t); return false;
        case CheckId::kA5: checkA5(ui); return false;
        case CheckId::kA1:
        case CheckId::kA7: return startTimed(id, ui, isTight);
    }
    return false;
}

// --- suite ---

// Order of the suite: B3 and A4 before A7, so that loss and re-identification cannot
// disturb the timing figures; A7 last because it disturbs the PLC data.
const CheckId kSuiteChecks[] = {CheckId::kB6, CheckId::kB3, CheckId::kA4, CheckId::kA1, CheckId::kA5, CheckId::kA7};
constexpr uint8_t kSuiteSteps = sizeof(kSuiteChecks) / sizeof(kSuiteChecks[0]);

void writeIdentification() {
    peekSnapshot();
    LineWriter writer = lineWriter();
    serial_port::addIdentification(writer, snapshot);
    serial_port::writeData(writer.line());
}

// Runs suite steps until a timed check is running or the suite is done (true).
bool runSuite(UiAccess& ui) {
    if (timed != Timed::kNone && !advanceTimed(ui)) {
        return false;
    }
    while (suite.step < kSuiteSteps) {
        const bool isRunning = startCheck(kSuiteChecks[suite.step++], ui, suite.isTight);
        if (isRunning) {
            return false;
        }
    }
    writeStats(ui);
    LineWriter writer = lineWriter();
    serial_proto::startOk(writer).uintValue("pass", suite.pass).uintValue("fail", suite.fail);
    serial_port::writeTerminal(writer.line());
    suite.isActive = false;
    return true;
}

bool startSuite(UiAccess& ui, bool isTight) {
    peekSnapshot();
    if (!isSensorOperational()) {
        serial_port::writeErr(serial_proto::Error::kNotOperational);
        return false;
    }
    suite = {true, isTight, 0, 0, 0};
    writeIdentification();
    writeInfo();
    return !runSuite(ui);
}

// --- button pin dump ---

struct PinProbe {
    const char* name;
    uint8_t pin;
    int lastLevel;
    uint32_t changes;
};

PinProbe pinProbes[] = {
    {"axis", ui_task::kPinAxisButton, -1, 0},
    {"gain", ui_task::kPinGainButton, -1, 0},
    {"page", ui_task::kPinPageButton, -1, 0},
};
uint32_t buttonPollsLeft = 0;

void startButtons() {
    for (PinProbe& probe : pinProbes) {
        probe.lastLevel = -1;
        probe.changes = 0;
    }
    buttonPollsLeft = kButtonPolls;
}

// One line per 100 ms: level (1 = high = released) and changes in that window.
bool advanceButtons() {
    --buttonPollsLeft;
    for (PinProbe& probe : pinProbes) {
        const int level = digitalRead(probe.pin);
        if (probe.lastLevel >= 0 && level != probe.lastLevel) {
            ++probe.changes;
        }
        probe.lastLevel = level;
    }
    if (buttonPollsLeft % kButtonReportPolls == 0) {
        LineWriter writer = lineWriter();
        for (PinProbe& probe : pinProbes) {
            char value[16];
            snprintf(value, sizeof(value), "%d/%lu", probe.lastLevel, static_cast<unsigned long>(probe.changes));
            writer.string(probe.name, value);
            probe.changes = 0;
        }
        serial_port::writeData(writer.line());
    }
    if (buttonPollsLeft > 0) {
        return false;
    }
    serial_port::writeOk();
    return true;
}

// --- raw frames ---

bool isCollectingRaw = false;
bool isRawComplete = false;
int64_t rawDeadlineUs = 0;

const char* rawFrameName(debug::RawFrame kind) {
    switch (kind) {
        case debug::RawFrame::kBurst: return "burst";
        case debug::RawFrame::kEeprom: return "eeprom";
        case debug::RawFrame::kEepromSkippedBusy: return "eeprom";
    }
    return "?";
}

void startRaw() {
    isCollectingRaw = true;
    isRawComplete = false;
    rawDeadlineUs = esp_timer_get_time() + kRawTimeoutUs;
    app::requestRawDump.store(true);
}

bool advanceRaw() {
    if (isRawComplete) {
        isCollectingRaw = false;
        serial_port::writeOk();
        return true;
    }
    if (esp_timer_get_time() > rawDeadlineUs) {
        isCollectingRaw = false;
        serial_port::writeErr(serial_proto::Error::kCommandFailed);
        return true;
    }
    return false;
}

// --- running verb ---

enum class Verb : uint8_t { kNone, kCheck, kSuite, kButtons, kRaw };
Verb running = Verb::kNone;

void startFault(const serial_proto::Request& request) {
    if (request.kind == Kind::kDbgFaultHang) {
        serial_port::writeOk();
        serial_port::flush();  // the OK must leave before the watchdog resets the controller
        app::hangAcquisition.store(true);
        return;
    }
    app::injectImplausibleFrames.store(request.isOn);
    LineWriter writer = lineWriter();
    serial_proto::startOk(writer).uintValue("frames", request.isOn ? 1 : 0);
    serial_port::writeTerminal(writer.line());
}

// Returns the verb that is now running (kNone if it completed at once).
Verb startVerb(const serial_proto::Request& request, UiAccess& ui) {
    switch (request.kind) {
        case Kind::kDbgInfo: writeInfo(); serial_port::writeOk(); return Verb::kNone;
        case Kind::kDbgStats: writeStats(ui); serial_port::writeOk(); return Verb::kNone;
        case Kind::kDbgFaultFrames:
        case Kind::kDbgFaultHang: startFault(request); return Verb::kNone;
        case Kind::kDbgButtons: startButtons(); return Verb::kButtons;
        case Kind::kDbgRaw: startRaw(); return Verb::kRaw;
        case Kind::kDbgSuite: return startSuite(ui, request.isTight) ? Verb::kSuite : Verb::kNone;
        case Kind::kDbgCheck:
            if (startCheck(request.check, ui, request.isTight)) {
                return Verb::kCheck;
            }
            serial_port::writeOk();
            return Verb::kNone;
        default: break;
    }
    serial_port::writeErr(serial_proto::Error::kUnknownCommand);
    return Verb::kNone;
}

}  // namespace

bool start(const serial_proto::Request& request, UiAccess& ui) {
    running = startVerb(request, ui);
    return running != Verb::kNone;
}

bool poll(UiAccess& ui) {
    bool isDone = true;
    switch (running) {
        case Verb::kCheck:
            isDone = advanceTimed(ui);
            if (isDone) {
                serial_port::writeOk();
            }
            break;
        case Verb::kSuite: isDone = runSuite(ui); break;
        case Verb::kButtons: isDone = advanceButtons(); break;
        case Verb::kRaw: isDone = advanceRaw(); break;
        case Verb::kNone: break;
    }
    if (isDone) {
        running = Verb::kNone;
    }
    return isDone;
}

void abort(UiAccess& ui) {
    if (timed == Timed::kRate) {
        restorePage(ui);
    }
    app::injectImplausibleFrames.store(false);
    timed = Timed::kNone;
    suite.isActive = false;
    isCollectingRaw = false;
    buttonPollsLeft = 0;
    running = Verb::kNone;
}

void writeHelp() {
    static const char* const kLines[] = {
        "DBG:INFO                firmware, reset reason, sensor, chip ID, calibration, ASIC STATUS, EtherCAT",
        "DBG:STATS               timing statistics and counters",
        "DBG:CHECK <id> [TIGHT]  one check: B3 B6 A1 A4 A5 A7 (A1 also reports A3)",
        "DBG:SUITE [TIGHT]       B6 B3 A4 A1/A3 A5 A7, ends with OK pass= fail=",
        "DBG:RAW                 raw burst and EEPROM frames",
        "DBG:BUTTONS             button pin levels for 3 s",
        "DBG:EEPROM              all 256 sensor EEPROM bytes as a table, sum and key",
        "DBG:FAULT FRAMES ON|OFF implausible sensor frames",
        "DBG:FAULT HANG          hang the acquisition task (watchdog reset)",
    };
    for (const char* line : kLines) {
        serial_port::writeData(line);
    }
}

void writeEepromTable(const uint8_t* eeprom) {
    for (size_t start = 0; start < senm3dx::kEepromSize; start += kEepromBytesPerLine) {
        char text[8 + 3 * kEepromBytesPerLine];
        int length = snprintf(text, sizeof(text), "0x%03X:", static_cast<unsigned>(senm3dx::kEepromFirstAddress + start));
        for (size_t i = 0; i < kEepromBytesPerLine; ++i) {
            length += snprintf(text + length, sizeof(text) - length, " %02X", eeprom[start + i]);
        }
        serial_port::writeData(text);
    }
    uint8_t copy[senm3dx::kEepromSize];
    memcpy(copy, eeprom, sizeof(copy));
    const uint8_t sum = senm3dx::byteSum(copy, sizeof(copy));
    const uint8_t key = copy[senm3dx::kEepromKeyIndex];
    LineWriter writer = lineWriter();
    writer.hexBytes("sum", &sum, 1)
        .string("checksum", sum == 0 ? "ok" : "error")
        .hex8("key", key)
        .string("key_valid", key == senm3dx::kEepromKeyValid ? "1" : "0")
        .hex8("checksum_byte", copy[senm3dx::kEepromChecksumIndex])
        .hex8("checksum_for_sum0", senm3dx::expectedChecksum(copy));
    serial_port::writeData(writer.line());
}

bool isCollectingRawFrames() {
    return isCollectingRaw;
}

void onRawFrame(const debug::Record& record) {
    const debug::RawFrame kind = debug::frameKind(record.a);
    LineWriter writer = lineWriter();
    writer.string("frame", rawFrameName(kind));
    if (kind == debug::RawFrame::kEepromSkippedBusy) {
        writer.string("skipped", "busy");
        serial_port::writeData(writer.line());
        isRawComplete = true;
        return;
    }
    const size_t length = debug::frameLength(record.a);
    const size_t offset = debug::frameOffset(record.a);
    uint8_t bytes[debug::kRawBytesPerRecord];
    size_t count = 0;
    for (; count < debug::kRawBytesPerRecord && offset + count < length; ++count) {
        bytes[count] = debug::unpackByte(count < 4 ? record.b : record.c, count % 4);
    }
    writer.uintValue("len", static_cast<uint32_t>(length)).uintValue("offset", static_cast<uint32_t>(offset));
    writer.hexBytes("bytes", bytes, count);
    serial_port::writeData(writer.line());
    if (kind == debug::RawFrame::kEeprom && offset + count >= length) {
        isRawComplete = true;
    }
}

}  // namespace debug_verbs

#endif  // SENM3DX_DEBUG
