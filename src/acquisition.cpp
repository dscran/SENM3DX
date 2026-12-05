// Rules for everything called from the cycle (design D12): no heap, no Serial/printf, no
// float formatting, no waiting except for the timer notification, no flash writes.
#include "acquisition.h"

#include <Arduino.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

#include "app.h"
#include "arbiter.h"
#include "conversion.h"
#include "ecat_pdo.h"
#include "ecat_port.h"
#include "envelope.h"
#include "hspi_transport.h"
#include "senm3dx_driver.h"
#include "senm3dx_frame.h"
#include "sensor_link.h"
#include "snapshot.h"
#include "timed_transport.h"

namespace acquisition {
namespace {

constexpr uint32_t kTimerFrequencyHz = 1000000;
constexpr uint32_t kPeriodUs = 1000;
constexpr uint32_t kTaskStackBytes = 6144;
constexpr UBaseType_t kTaskPriority = configMAX_PRIORITIES - 1;
constexpr BaseType_t kCore = 1;
constexpr uint32_t kWatchdogTimeoutMs = 100;
constexpr uint32_t kStackCheckIntervalCycles = 1000;

TaskHandle_t taskHandle = nullptr;

senm3dx::HspiTransport sensorSpi;
#ifdef SENM3DX_DEBUG
TimedTransport timedSpi(sensorSpi);
senm3dx::Driver sensor(timedSpi);
#else
senm3dx::Driver sensor(sensorSpi);
#endif
senm3dx::SensorLink sensorLink(sensor);
arbiter::Arbiter commandArbiter(sensor);
ecat_pdo::Handshake handshake;
conversion::EnvelopeAccumulator envelopes;
conversion::Coefficients coefficients = conversion::coefficientsFrom({calblock::Status::kAbsent, {}});

ui::Snapshot snapshot{};
uint8_t inputImage[ecat_pdo::kInputSize] = {};
uint8_t outputImage[ecat_pdo::kOutputSize] = {};
uint8_t ecatStatus = 0;
uint16_t sampleCounter = 0;
senm3dx::LinkState lastLinkState = senm3dx::LinkState::kAbsent;
senm3dx::LinkFailure lastLinkFailure = senm3dx::LinkFailure::kNone;

void IRAM_ATTR onTimerTick() {
    BaseType_t higherPriorityTaskWoken = pdFALSE;
    vTaskNotifyGiveFromISR(taskHandle, &higherPriorityTaskWoken);
    portYIELD_FROM_ISR(higherPriorityTaskWoken);
}

void log(debug::Event event, int32_t a, int32_t b = 0, int32_t c = 0) {
    app::debugRing.push({snapshot.sampleCount, event, a, b, c});
}

#ifdef SENM3DX_DEBUG
// Verification counters (design D12): updated here, published in the snapshot, printed by
// the UI task. Sample numbers are snapshot.sampleCount of the cycle in which the event
// happened.
debug::Counters& counters = snapshot.counters;
bool wasInjecting = false;
bool isAwaitingFirstValid = false;
debug::PhaseTimings* cycleTimings = nullptr;  // phase at the start of the running cycle

debug::PhaseTimings* timingsFor(senm3dx::LinkState state) {
    switch (state) {
        case senm3dx::LinkState::kIdentifying:
            return &counters.timings[static_cast<size_t>(debug::Phase::kIdentifying)];
        case senm3dx::LinkState::kOperational:
            return &counters.timings[static_cast<size_t>(debug::Phase::kOperational)];
        case senm3dx::LinkState::kAbsent:
        case senm3dx::LinkState::kLost:
            break;
    }
    return nullptr;
}

void traceInjection(bool isInjecting) {
    if (isInjecting && !wasInjecting) {
        counters.link.injectSample = snapshot.sampleCount;
    }
    wasInjecting = isInjecting;
}

void traceLinkState(senm3dx::LinkState state) {
    switch (state) {
        case senm3dx::LinkState::kLost: counters.link.lostSample = snapshot.sampleCount; break;
        case senm3dx::LinkState::kIdentifying: counters.link.identifyingSample = snapshot.sampleCount; break;
        case senm3dx::LinkState::kOperational:
            counters.link.operationalSample = snapshot.sampleCount;
            isAwaitingFirstValid = true;
            break;
        case senm3dx::LinkState::kAbsent: break;
    }
}

void traceSample(bool isValid, bool isInGainSwitch) {
    counters.gainGap.add(isInGainSwitch);
    if (isAwaitingFirstValid && isValid) {
        counters.link.firstValidSample = snapshot.sampleCount;
        isAwaitingFirstValid = false;
    }
    counters.writeFrames = sensor.writeFrames();
}

void timeMainTask(uint32_t us) {
    debug::PhaseTimings* timings = timingsFor(sensorLink.state());
    if (timings != nullptr) {
        timings->mainTask.add(us);
    }
}

void traceEcatStatus(uint8_t status) {
    const bool isOp = (status & ecat_port::kEsmMask) == ecat_port::kEsmOp;
    if (isOp && counters.bootToOpMs == 0) {
        counters.bootToOpMs = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    }
}
#endif

void onBecameOperational() {
    const senm3dx::SensorIdentity& identity = sensorLink.identity();
    coefficients = conversion::coefficientsFrom(identity.calibration);
    commandArbiter.adoptState(sensorLink.initialChannelState());
    memcpy(snapshot.chipId, identity.chipId, sizeof(snapshot.chipId));
    snapshot.calStatus = identity.calibration.status;
    snapshot.calDateDays = identity.calibration.block.calDateDays;
    snapshot.isAsicEepromInvalid = identity.asicEepromInvalid;
    log(debug::Event::kCalibration, static_cast<int32_t>(identity.calibration.status));
}

// Logs state changes and, while absent, changes of the probe failure reason.
void trackLinkState() {
    const senm3dx::LinkState state = sensorLink.state();
    const senm3dx::LinkFailure failure = sensorLink.lastFailure();
    if (state == lastLinkState && failure == lastLinkFailure) {
        return;
    }
#ifdef SENM3DX_DEBUG
    if (state != lastLinkState) {
        traceLinkState(state);
    }
#endif
    lastLinkState = state;
    lastLinkFailure = failure;
    log(debug::Event::kLinkState, static_cast<int32_t>(state), static_cast<int32_t>(failure));
}

// Panel commands go into the arbiter queue in arrival order, as long as it has room.
void drainPanelCommands() {
    arbiter::Command command{};
    while (!commandArbiter.isQueueFull() && xQueueReceive(app::commandQueue, &command, 0) == pdTRUE) {
        commandArbiter.submit(command);
    }
}

void handleOutcome(const arbiter::Outcome& outcome) {
    if (!outcome.isDone) {
        return;
    }
    const bool isPlc = outcome.source == arbiter::Source::kPlc;
    if (isPlc) {
        handshake.onOutcome(outcome.tag, outcome.isError);
    } else if (outcome.isError) {
        ++snapshot.panelErrors;
    }
    log(debug::Event::kCommandDone, isPlc ? 1 : 0, outcome.tag, outcome.isError ? 1 : 0);
}

void pollPlcCommand() {
    ecat_port::readOutputs(outputImage);
    arbiter::Command command{};
    const ecat_pdo::Outputs outputs = ecat_pdo::unpackOutputs(outputImage);
    if (!handshake.poll(ecat_port::areOutputsValid(ecatStatus), outputs, command)) {
        return;
    }
    if (!commandArbiter.submit(command)) {
        handshake.onOutcome(command.tag, true);  // no room: rejected
    }
}

void exchangeProcessData(const senm3dx::RawSample& raw, const conversion::Measurement& measurement,
                         bool isValid) {
    ecat_pdo::InputData data{};
    data.measurement = measurement;
    data.raw = raw;
    data.sampleCounter = sampleCounter;
    data.state = commandArbiter.state();
    data.isDataValid = isValid;
    data.isSensorOperational = sensorLink.isOperational();
    data.calStatus = snapshot.calStatus;
    data.isAsicEepromInvalid = snapshot.isAsicEepromInvalid;
    data.isCmdError = handshake.isCmdError();
    data.cmdAck = handshake.cmdAck();
    ecat_pdo::packInputs(data, inputImage);
    if (!app::isEcatPresent) {
        return;
    }
    ecat_port::writeInputs(inputImage);
#ifdef SENM3DX_DEBUG
    const int64_t mainTaskStartUs = esp_timer_get_time();
    const uint8_t status = ecat_port::mainTask();
    timeMainTask(static_cast<uint32_t>(esp_timer_get_time() - mainTaskStartUs));
    traceEcatStatus(status);
#else
    const uint8_t status = ecat_port::mainTask();
#endif
    if (status != ecatStatus) {
        log(debug::Event::kEcatState, status);
    }
    ecatStatus = status;
    pollPlcCommand();
}

void publishSnapshot(const senm3dx::RawSample& raw, const conversion::Measurement& measurement, bool isValid) {
    snapshot.isDataValid = isValid;
    snapshot.measurement = measurement;
    snapshot.raw = raw;
    snapshot.state = commandArbiter.state();
    snapshot.linkState = sensorLink.state();
    snapshot.ecatStatus = ecatStatus;
    snapshot.isEcatPresent = app::isEcatPresent;
    snapshot.envelope = envelopes.last();
    xQueueOverwrite(app::snapshotQueue, &snapshot);
}

#ifdef SENM3DX_DEBUG
constexpr size_t kDumpBurstLength = 16;  // header + 9 data bytes + 4 bytes beyond 0x47
constexpr size_t kDumpEepromLength = senm3dx::Driver::kMaxDiagnosticFrameLength;

void logRawFrame(debug::RawFrame kind, const uint8_t* bytes, size_t length) {
    for (size_t offset = 0; offset < length; offset += debug::kRawBytesPerRecord) {
        const size_t remaining = length - offset;
        const int32_t first = debug::packBytes(bytes + offset, remaining);
        const int32_t second = remaining > 4 ? debug::packBytes(bytes + offset + 4, remaining - 4) : 0;
        log(debug::Event::kRawFrame, debug::frameHeader(kind, length, offset), first, second);
    }
}

// Diagnostics (serial 'r'): raw burst frame, then a long EEPROM read of the chip ID address,
// unless the sensor reports busy (datasheet: no EEPROM access while busy).
void dumpRawFrames() {
    uint8_t burst[kDumpBurstLength];
    sensor.readBurstFrame(burst, sizeof(burst));
    logRawFrame(debug::RawFrame::kBurst, burst, sizeof(burst));
    const uint8_t status = burst[senm3dx::frame::kReadHeaderLength];
    if ((status & senm3dx::frame::kStatusBusy) != 0) {
        log(debug::Event::kRawFrame, debug::frameHeader(debug::RawFrame::kEepromSkippedBusy, 0, 0), 0, 0);
        return;
    }
    uint8_t eeprom[kDumpEepromLength];
    sensor.readEepromFrame(senm3dx::SensorLink::kChipIdAddress, eeprom, sizeof(eeprom));
    logRawFrame(debug::RawFrame::kEeprom, eeprom, sizeof(eeprom));
}
#endif

void runCycle() {
#ifdef SENM3DX_DEBUG
    if (app::requestRawDump.exchange(false)) {
        dumpRawFrames();
    }
    const bool isInjecting = app::injectImplausibleFrames.load(std::memory_order_relaxed);
    sensor.setInjectImplausibleFrames(isInjecting);
    traceInjection(isInjecting);
    cycleTimings = timingsFor(sensorLink.state());
    timedSpi.setTarget(cycleTimings);
    while (app::hangAcquisition.load(std::memory_order_relaxed)) {
        // fault injection: the task watchdog must reset the controller
    }
#endif
    const senm3dx::LinkCycle link = sensorLink.runCycle();
    if (sensorLink.takeBecameOperational()) {
        onBecameOperational();
    }
    trackLinkState();

    drainPanelCommands();
    const bool isOperational = sensorLink.isOperational();
    const arbiter::CycleResult result = commandArbiter.runCycle(isOperational, link.sample.status);
    handleOutcome(result.outcome);

    const bool isValid = isOperational && link.isPlausible && result.isSampleValid;
    const conversion::Measurement measurement =
        conversion::convert(coefficients, link.sample, commandArbiter.state(), isValid);
    envelopes.add(measurement, isValid);
#ifdef SENM3DX_DEBUG
    traceSample(isValid, !result.isSampleValid);
#endif

    exchangeProcessData(link.sample, measurement, isValid);
    ++sampleCounter;
    ++snapshot.sampleCount;
    publishSnapshot(link.sample, measurement, isValid);
}

void recordTiming(uint32_t pendingTicks, uint32_t cycleUs) {
    const uint32_t missedTicks = pendingTicks > 1 ? pendingTicks - 1 : 0;
    const bool isOverrun = missedTicks > 0 || cycleUs > kPeriodUs;
    snapshot.lastCycleUs = cycleUs;
    if (cycleUs > snapshot.maxCycleUs) {
        snapshot.maxCycleUs = cycleUs;
    }
    if (isOverrun) {
        snapshot.overruns += missedTicks > 0 ? missedTicks : 1;
        log(debug::Event::kOverrun, static_cast<int32_t>(snapshot.overruns), static_cast<int32_t>(cycleUs));
    }
}

void subscribeWatchdog() {
    const esp_task_wdt_config_t config = {
        .timeout_ms = kWatchdogTimeoutMs,
        .idle_core_mask = 0,  // supervise the acquisition task only
        .trigger_panic = true,
    };
    if (esp_task_wdt_reconfigure(&config) != ESP_OK) {
        esp_task_wdt_init(&config);
    }
    esp_task_wdt_add(nullptr);
}

void startTimer() {
    hw_timer_t* timer = timerBegin(kTimerFrequencyHz);
    timerAttachInterrupt(timer, &onTimerTick);
    timerAlarm(timer, kPeriodUs, true, 0);
}

void taskMain(void*) {
    subscribeWatchdog();
    startTimer();  // from this task, so the timer interrupt is allocated on core 1
    uint32_t stackCheckCountdown = 0;
    for (;;) {
        const uint32_t pendingTicks = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const int64_t startUs = esp_timer_get_time();
        runCycle();
        const uint32_t cycleUs = static_cast<uint32_t>(esp_timer_get_time() - startUs);
        recordTiming(pendingTicks, cycleUs);
#ifdef SENM3DX_DEBUG
        if (cycleTimings != nullptr) {
            cycleTimings->cycle.add(cycleUs);  // published with the next snapshot
        }
#endif
        if (stackCheckCountdown-- == 0) {
            stackCheckCountdown = kStackCheckIntervalCycles;
            snapshot.acqStackFreeBytes = uxTaskGetStackHighWaterMark(nullptr);
        }
        esp_task_wdt_reset();
    }
}

}  // namespace

void start() {
    sensorSpi.begin();
    xTaskCreatePinnedToCore(taskMain, "acq", kTaskStackBytes, nullptr, kTaskPriority, &taskHandle, kCore);
}

}  // namespace acquisition
