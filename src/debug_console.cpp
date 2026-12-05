#ifdef SENM3DX_DEBUG

#include "debug_console.h"

#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "app.h"
#include "arbiter.h"
#include "debug_stats.h"
#include "eeprom_dump.h"
#include "format.h"
#include "fw_version.h"
#include "reset_reason.h"
#include "senm3dx_frame.h"
#include "snapshot.h"
#include "ui_task.h"

namespace debug_console {
namespace {

// Pass criteria of the CHECK commands; keep in sync with docs/verification.md.
struct Thresholds {
    uint32_t rateToleranceSamples;  // A1: samples in the window = window_ms +/- this
    uint32_t lostAfterSamples;      // A7: implausible samples until the sensor is lost
};
constexpr Thresholds kNormalThresholds{10, 10};
constexpr Thresholds kTightThresholds{0, 9};  // 't': deliberately wrong, the checks must FAIL

constexpr int64_t kRateWindowUs = 10000000;  // A1/A3: 10 s
constexpr int64_t kPageCycleUs = 1000000;    // A3: next page every second, PLOT included
constexpr uint32_t kMinRenderRateDeciHz = 95;   // A3: display at 10 Hz +/- 0.5 Hz
constexpr uint32_t kMaxRenderRateDeciHz = 105;
constexpr int64_t kLossTimeoutUs = 1000000;      // A7: sensor must be lost within this
constexpr int64_t kRecoveryTimeoutUs = 3000000;  // A7: and valid again within this
constexpr int kQueueFloodCommands = 20;          // A5: more than the queue depth (8)

bool isTight = false;
ui::Snapshot snapshot{};  // latest acquisition snapshot, peeked when needed

const Thresholds& thresholds() {
    return isTight ? kTightThresholds : kNormalThresholds;
}

void peekSnapshot() {
    xQueuePeek(app::snapshotQueue, &snapshot, 0);
}

bool isSensorOperational() {
    return snapshot.linkState == senm3dx::LinkState::kOperational;
}

const char* verdict(bool isPass) {
    return isPass ? "PASS" : "FAIL";
}

unsigned long ul(uint32_t value) {
    return static_cast<unsigned long>(value);
}

// --- reports ('i', 's') ---

void printInfo() {
    peekSnapshot();
    char chipId[16];
    ui::formatChipId(chipId, sizeof(chipId), snapshot.chipId, senm3dx::kChipIdLength);
    Serial.printf("firmware      %s\n", FW_VERSION);
    Serial.printf("reset reason  %s\n", resetReasonLabel(app::resetReason));
    Serial.printf("sensor        %s\n", ui::linkStateLabel(snapshot.linkState));
    Serial.printf("chip ID       %s\n", chipId);
    if (snapshot.calStatus == calblock::Status::kValid) {
        char date[12];
        ui::formatDate(date, sizeof(date), snapshot.calDateDays);
        Serial.printf("calibration   valid %s\n", date);
    } else {
        Serial.printf("calibration   %s\n", ui::calStatusLabel(snapshot.calStatus));
    }
    const uint8_t status = snapshot.raw.status;
    namespace frame = senm3dx::frame;
    Serial.printf("ASIC STATUS   0x%02X: checksum error %d, key invalid %d, busy %d (at identification: %s)\n",
                  status, (status & frame::kStatusEepromChecksumError) != 0 ? 1 : 0,
                  (status & frame::kStatusEepromKeyInvalid) != 0 ? 1 : 0, (status & frame::kStatusBusy) != 0 ? 1 : 0,
                  snapshot.isAsicEepromInvalid ? "EEPROM invalid" : "EEPROM ok");
}

void printTimingRow(const char* name, debug::TimingStat debug::PhaseTimings::*member) {
    Serial.printf("  %-9s", name);
    for (const debug::PhaseTimings& phase : snapshot.counters.timings) {
        const debug::TimingStat& stat = phase.*member;
        Serial.printf("  %8lu %5lu/%5lu/%5lu", ul(stat.count), ul(stat.minUs), ul(stat.meanUs()), ul(stat.maxUs));
    }
    Serial.println();
}

void printStats(const UiAccess& ui) {
    peekSnapshot();
    const debug::Counters& counters = snapshot.counters;
    Serial.println("timing [us]       identifying: n min/mean/max   operational: n min/mean/max");
    printTimingRow("burst", &debug::PhaseTimings::burst);
    printTimingRow("EEPROM", &debug::PhaseTimings::eepromRead);
    printTimingRow("MainTask", &debug::PhaseTimings::mainTask);
    printTimingRow("cycle", &debug::PhaseTimings::cycle);
    Serial.printf("all cycles      max %lu us, last %lu us, overruns %lu\n", ul(snapshot.maxCycleUs),
                  ul(snapshot.lastCycleUs), ul(snapshot.overruns));
    Serial.printf("samples         %lu\n", ul(snapshot.sampleCount));
    Serial.printf("SPI write frames %lu\n", ul(counters.writeFrames));
    Serial.printf("gain changes    %lu, invalid samples last %lu, max %lu\n", ul(counters.gainGap.count),
                  ul(counters.gainGap.last), ul(counters.gainGap.max));
    if (counters.bootToOpMs == 0) {
        Serial.println("boot to OP      not reached");
    } else {
        Serial.printf("boot to OP      %lu ms\n", ul(counters.bootToOpMs));
    }
    Serial.printf("dropped         commands %lu, debug records %lu\n", ul(ui.droppedCommands),
                  ul(app::debugRing.dropped()));
    Serial.printf("stack free      acq %lu B, ui %lu B\n", ul(snapshot.acqStackFreeBytes),
                  ul(uxTaskGetStackHighWaterMark(nullptr)));
}

// --- single-shot checks ('q', 'w') ---

void floodCommandQueue(UiAccess& ui) {
    const uint32_t before = ui.droppedCommands;
    arbiter::Command noOp{};  // kSet with nothing selected: completes without a write
    noOp.source = arbiter::Source::kPanel;
    for (int i = 0; i < kQueueFloodCommands; ++i) {
        if (xQueueSend(app::commandQueue, &noOp, 0) != pdTRUE) {
            ++ui.droppedCommands;
        }
    }
    Serial.printf("CHECK A5 %s dropped_before=%lu dropped_after=%lu\n", verdict(ui.droppedCommands > before),
                  ul(before), ul(ui.droppedCommands));
}

void checkWriteFrames() {
    peekSnapshot();
    const uint32_t writes = snapshot.counters.writeFrames;
    Serial.printf("CHECK B6 %s write_frames=%lu sensor=%s\n", verdict(writes == 0), ul(writes),
                  ui::linkStateLabel(snapshot.linkState));
}

// --- timed checks ('a', 'l'), advanced at every poll ---

enum class Running : uint8_t { kNone, kRate, kLoss };
Running running = Running::kNone;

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

bool startCheck(Running check, const char* id) {
    if (running != Running::kNone) {
        Serial.printf("CHECK %s FAIL reason=another_check_running\n", id);
        return false;
    }
    peekSnapshot();
    if (!isSensorOperational()) {
        Serial.printf("CHECK %s FAIL reason=sensor_%s\n", id, ui::linkStateLabel(snapshot.linkState));
        return false;
    }
    running = check;
    return true;
}

void startRateCheck(UiAccess& ui) {
    if (!startCheck(Running::kRate, "A1")) {
        return;
    }
    const int64_t now = esp_timer_get_time();
    rate = {now, now + kPageCycleUs, snapshot.sampleCount, snapshot.overruns, ui.renders.count, ui.panel.page()};
    ui.renders.maxUs = 0;  // max_render_us covers this window only
    Serial.println("A1/A3: 10 s window, cycling pages");
}

void finishRateCheck(UiAccess& ui, int64_t now) {
    peekSnapshot();
    const uint32_t windowUs = static_cast<uint32_t>(now - rate.startUs);
    const uint32_t samples = snapshot.sampleCount - rate.startSamples;
    const uint32_t expected = (windowUs + 500) / 1000;
    const uint32_t deviation = samples > expected ? samples - expected : expected - samples;
    const uint32_t overruns = snapshot.overruns - rate.startOverruns;
    const uint32_t renders = ui.renders.count - rate.startRenders;
    const uint32_t renderDeciHz = static_cast<uint32_t>(static_cast<uint64_t>(renders) * 10000000 / windowUs);

    const bool isRatePass = deviation <= thresholds().rateToleranceSamples && overruns == 0;
    const bool isDisplayPass =
        overruns == 0 && renderDeciHz >= kMinRenderRateDeciHz && renderDeciHz <= kMaxRenderRateDeciHz;
    Serial.printf("CHECK A1 %s samples=%lu expected=%lu tolerance=%lu window_us=%lu overruns=%lu\n",
                  verdict(isRatePass), ul(samples), ul(expected), ul(thresholds().rateToleranceSamples),
                  ul(windowUs), ul(overruns));
    Serial.printf("CHECK A3 %s renders=%lu render_hz=%lu.%lu max_render_us=%lu overruns=%lu\n",
                  verdict(isDisplayPass), ul(renders), ul(renderDeciHz / 10), ul(renderDeciHz % 10),
                  ul(ui.renders.maxUs), ul(overruns));
    while (ui.panel.page() != rate.startPage) {
        ui.panel.onPageButton();
    }
    running = Running::kNone;
}

void advanceRateCheck(UiAccess& ui) {
    const int64_t now = esp_timer_get_time();
    if (now - rate.startUs >= kRateWindowUs) {
        finishRateCheck(ui, now);
        return;
    }
    if (now >= rate.nextPageUs) {
        ui.panel.onPageButton();
        rate.nextPageUs += kPageCycleUs;
    }
}

void startLossCheck() {
    if (!startCheck(Running::kLoss, "A7")) {
        return;
    }
    loss = {esp_timer_get_time() + kLossTimeoutUs, false, snapshot.counters.link};
    app::injectImplausibleFrames.store(true);
    Serial.println("A7: injecting implausible frames");
}

void endLossCheck() {
    app::injectImplausibleFrames.store(false);
    running = Running::kNone;
}

// Lost after exactly N implausible samples; re-identified (chip ID and calibration read in
// the identifying state) before the first valid sample.
void finishLossCheck() {
    const debug::LinkTrace& trace = snapshot.counters.link;
    const uint32_t lostAfter = trace.lostSample - trace.injectSample + 1;
    const bool isReidentified = trace.identifyingSample > trace.lostSample &&
                                trace.operationalSample > trace.identifyingSample &&
                                trace.firstValidSample >= trace.operationalSample;
    const bool isPass = lostAfter == thresholds().lostAfterSamples && isReidentified;
    Serial.printf(
        "CHECK A7 %s lost_after=%lu expected=%lu reprobe_after=%lu identify_cycles=%lu valid_after=%lu "
        "cal=%s\n",
        verdict(isPass), ul(lostAfter), ul(thresholds().lostAfterSamples),
        ul(trace.identifyingSample - trace.lostSample), ul(trace.operationalSample - trace.identifyingSample),
        ul(trace.firstValidSample - trace.operationalSample), ui::calStatusLabel(snapshot.calStatus));
    endLossCheck();
}

void advanceLossCheck() {
    peekSnapshot();
    const int64_t now = esp_timer_get_time();
    const debug::LinkTrace& trace = snapshot.counters.link;
    if (!loss.isLost) {
        if (trace.lostSample != loss.start.lostSample) {
            loss.isLost = true;
            loss.deadlineUs = now + kRecoveryTimeoutUs;
            app::injectImplausibleFrames.store(false);  // let the sensor recover
        } else if (now > loss.deadlineUs) {
            Serial.println("CHECK A7 FAIL reason=not_lost");
            endLossCheck();
        }
        return;
    }
    if (trace.firstValidSample != loss.start.firstValidSample && trace.firstValidSample > trace.lostSample) {
        finishLossCheck();
    } else if (now > loss.deadlineUs) {
        Serial.printf("CHECK A7 FAIL reason=no_recovery sensor=%s\n", ui::linkStateLabel(snapshot.linkState));
        endLossCheck();
    }
}

void advanceChecks(UiAccess& ui) {
    switch (running) {
        case Running::kRate: advanceRateCheck(ui); break;
        case Running::kLoss: advanceLossCheck(); break;
        case Running::kNone: break;
    }
}

// --- button pin dump ('b') ---

// Raw button pin levels for 3 s. Sampled at every 10 ms poll; every 100 ms one line with
// each pin's current level and how often it changed in that window (changes without a
// press = floating or marginal input).
constexpr uint32_t kButtonDumpPolls = 300;
constexpr uint32_t kButtonDumpReportPolls = 10;

struct PinProbe {
    const char* name;
    uint8_t pin;
    int lastLevel;
    uint32_t changes;
};

PinProbe pinProbes[] = {
    {"axis GPIO4", ui_task::kPinAxisButton, -1, 0},
    {"gain GPIO17", ui_task::kPinGainButton, -1, 0},
    {"page GPIO2", ui_task::kPinPageButton, -1, 0},
};
uint32_t buttonDumpPollsLeft = 0;

void startButtonDump() {
    for (PinProbe& probe : pinProbes) {
        probe.lastLevel = -1;
        probe.changes = 0;
    }
    buttonDumpPollsLeft = kButtonDumpPolls;
    Serial.println("button pins, level/changes per 100 ms (1 = high = released for active-low):");
}

void printButtonLevels() {
    for (PinProbe& probe : pinProbes) {
        Serial.printf("  %s %d/%lu", probe.name, probe.lastLevel, ul(probe.changes));
        probe.changes = 0;
    }
    Serial.println();
}

void sampleButtonLevels() {
    if (buttonDumpPollsLeft == 0) {
        return;
    }
    --buttonDumpPollsLeft;
    for (PinProbe& probe : pinProbes) {
        const int level = digitalRead(probe.pin);
        if (probe.lastLevel >= 0 && level != probe.lastLevel) {
            ++probe.changes;
        }
        probe.lastLevel = level;
    }
    if (buttonDumpPollsLeft % kButtonDumpReportPolls == 0) {
        printButtonLevels();
    }
}

// --- sensor EEPROM dump ('e') ---

constexpr size_t kEepromRows = senm3dx::kEepromSize / debug::kRawBytesPerRecord;  // 8-byte records
constexpr size_t kEepromBytesPerLine = 16;

uint8_t eepromBytes[senm3dx::kEepromSize] = {};
bool isEepromRowReceived[kEepromRows] = {};
size_t eepromRowsReceived = 0;

void resetEepromDump() {
    for (bool& isReceived : isEepromRowReceived) {
        isReceived = false;
    }
    eepromRowsReceived = 0;
}

void startEepromDump() {
    resetEepromDump();
    app::requestEepromDump.store(true);
    Serial.println("EEPROM dump: reading 256 bytes, one per cycle");
}

const char* eepromDumpFailureLabel(debug::EepromDumpFailure failure) {
    switch (failure) {
        case debug::EepromDumpFailure::kNoAck: return "no_ack";
        case debug::EepromDumpFailure::kBusyTimeout: return "busy_timeout";
        case debug::EepromDumpFailure::kNotOperational: return "sensor_not_operational";
    }
    return "?";
}

void printEepromLine(size_t lineStart) {
    Serial.printf("  0x%03X:", static_cast<unsigned>(senm3dx::kEepromFirstAddress + lineStart));
    for (size_t i = lineStart; i < lineStart + kEepromBytesPerLine; ++i) {
        if (isEepromRowReceived[i / debug::kRawBytesPerRecord]) {
            Serial.printf(" %02X", eepromBytes[i]);
        } else {
            Serial.print(" --");  // record dropped from the debug ring
        }
    }
    Serial.println();
}

void printEepromSummary() {
    const uint8_t sum = senm3dx::byteSum(eepromBytes, senm3dx::kEepromSize);
    const uint8_t key = eepromBytes[senm3dx::kEepromKeyIndex];
    const uint8_t checksum = eepromBytes[senm3dx::kEepromChecksumIndex];
    Serial.printf("  sum of all 256 bytes mod 256 = 0x%02X (%s)\n", sum,
                  sum == 0 ? "checksum ok" : "checksum error");
    Serial.printf("  key 0x1FE = 0x%02X (%s)\n", key, key == senm3dx::kEepromKeyValid ? "valid" : "expected 0xA5");
    Serial.printf("  checksum 0x1FF = 0x%02X, for sum 0: 0x%02X\n", checksum, senm3dx::expectedChecksum(eepromBytes));
}

void printEepromDump() {
    Serial.println("EEPROM dump 0x100-0x1FF:");
    for (size_t line = 0; line < senm3dx::kEepromSize; line += kEepromBytesPerLine) {
        printEepromLine(line);
    }
    if (eepromRowsReceived == kEepromRows) {
        printEepromSummary();
    } else {
        Serial.printf("  %lu of %lu records lost (debug ring full), no sum\n", ul(kEepromRows - eepromRowsReceived),
                      ul(kEepromRows));
    }
}

// --- command dispatch ---

void printHelp() {
    Serial.println(
        "reports:  i info, s statistics\n"
        "checks:   a A1/A3 rate + display (10 s), l A7 loss/recovery, q A5 command queue, w B6 write frames,\n"
        "          t toggle tightened thresholds (checks must FAIL)\n"
        "faults:   f implausible frames on/off, h hang acquisition (watchdog reset)\n"
        "diag:     r raw burst + EEPROM frames, b button pin levels for 3 s,\n"
        "          e sensor EEPROM dump (256 bytes, sum, key)");
}

void handleCommand(char command, UiAccess& ui) {
    switch (command) {
        case 'i': printInfo(); break;
        case 's': printStats(ui); break;
        case 'a': startRateCheck(ui); break;
        case 'l': startLossCheck(); break;
        case 'q': floodCommandQueue(ui); break;
        case 'w': checkWriteFrames(); break;
        case 't':
            isTight = !isTight;
            Serial.printf("tightened thresholds: %d\n", isTight ? 1 : 0);
            break;
        case 'f':
            app::injectImplausibleFrames.store(!app::injectImplausibleFrames.load());
            Serial.printf("inject implausible frames: %d\n", app::injectImplausibleFrames.load() ? 1 : 0);
            break;
        case 'h':
            Serial.println("hanging the acquisition task");
            app::hangAcquisition.store(true);
            break;
        case 'r': app::requestRawDump.store(true); break;
        case 'b': startButtonDump(); break;
        case 'e': startEepromDump(); break;
        case '?': printHelp(); break;
        default: break;
    }
}

}  // namespace

void onEepromDumpRecord(const debug::Record& record) {
    if (record.a == debug::kEepromDumpFailed) {
        Serial.printf("EEPROM dump FAILED at 0x%03X: %s\n",
                      static_cast<unsigned>(senm3dx::kEepromFirstAddress + static_cast<size_t>(record.b)),
                      eepromDumpFailureLabel(static_cast<debug::EepromDumpFailure>(record.c)));
        resetEepromDump();
        return;
    }
    const size_t index = static_cast<size_t>(record.a);
    if (index + debug::kRawBytesPerRecord > senm3dx::kEepromSize) {
        return;
    }
    for (size_t i = 0; i < debug::kRawBytesPerRecord; ++i) {
        eepromBytes[index + i] = debug::unpackByte(i < 4 ? record.b : record.c, i % 4);
    }
    const size_t row = index / debug::kRawBytesPerRecord;
    if (!isEepromRowReceived[row]) {
        isEepromRowReceived[row] = true;
        ++eepromRowsReceived;
    }
    if (row == kEepromRows - 1) {
        printEepromDump();
        resetEepromDump();
    }
}

void poll(UiAccess& ui) {
    while (Serial.available() > 0) {
        handleCommand(static_cast<char>(Serial.read()), ui);
    }
    advanceChecks(ui);
    sampleButtonLevels();
}

}  // namespace debug_console

#endif  // SENM3DX_DEBUG
