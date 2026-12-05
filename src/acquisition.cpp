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
#include "eeprom_reader.h"
#include "envelope.h"
#include "hspi_transport.h"
#include "measure.h"
#include "overruns.h"
#include "senm3dx_driver.h"
#include "senm3dx_frame.h"
#include "sensor_link.h"
#include "service.h"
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
timing::OverrunCounter overrunCounter(kPeriodUs);

// Serial service requests (design S2). One request at a time is guaranteed by the UI task.
conversion::MeasureAccumulator measureAccumulator;
senm3dx::EepromReader eepromReader;
uint8_t measurementTag = 0;
uint8_t eepromTag = 0;
bool hasLastResultTag = false;
uint8_t lastResultTag = 0;      // tag of the last result produced
bool hasCancelledCommand = false;
uint8_t cancelledCommandTag = 0;  // aborted serial command still in flight: drop its result
service::Result serviceResult;    // static: too large for the task stack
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
    counters.commandWrites = commandArbiter.commandWrites();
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

// Panel and serial commands go into the arbiter queue in arrival order, as long as it has room.
void drainCommandQueue() {
    arbiter::Command command{};
    while (!commandArbiter.isQueueFull() && xQueueReceive(app::commandQueue, &command, 0) == pdTRUE) {
        commandArbiter.submit(command);
    }
}

// Every request produces exactly one result, except an aborted measurement or EEPROM read
// (stopped at once) and an aborted serial command (its result is dropped here). So the
// one-slot queue never receives a stale result after the result the UI waits for.
void sendServiceResult() {
    hasLastResultTag = true;
    lastResultTag = serviceResult.tag;
    if (hasCancelledCommand && serviceResult.tag == cancelledCommandTag) {
        hasCancelledCommand = false;
        return;
    }
    xQueueOverwrite(app::serviceResultQueue, &serviceResult);
}

// ABORT of request `tag`: stop a running measurement or EEPROM read; otherwise, unless its
// result was already produced, it is a serial command still in flight.
void cancelServiceRequest(uint8_t tag) {
    if (measureAccumulator.isRunning() && measurementTag == tag) {
        measureAccumulator.cancel();
        return;
    }
    if (eepromReader.isRunning() && eepromTag == tag) {
        eepromReader.abort();
        return;
    }
    if (hasLastResultTag && lastResultTag == tag) {
        return;
    }
    hasCancelledCommand = true;
    cancelledCommandTag = tag;
}

// Serial GAIN/CHEN: outcome with the read-back state, as a service result.
void sendCommandResult(const arbiter::Outcome& outcome) {
    serviceResult.kind = service::ResultKind::kCommand;
    serviceResult.tag = outcome.tag;
    serviceResult.commandFailure = outcome.failure;
    serviceResult.state = commandArbiter.state();
    sendServiceResult();
}

void handleOutcome(const arbiter::Outcome& outcome) {
    if (!outcome.isDone) {
        return;
    }
    switch (outcome.source) {
        case arbiter::Source::kPlc: handshake.onOutcome(outcome.tag, outcome.isError); break;
        case arbiter::Source::kSerial: sendCommandResult(outcome); break;
        case arbiter::Source::kPanel:
            if (outcome.isError) {
                ++snapshot.panelErrors;
            }
            break;
    }
    log(debug::Event::kCommandDone, static_cast<int32_t>(outcome.source), outcome.tag, outcome.isError ? 1 : 0);
}

void startServiceRequest(const service::Request& request) {
    switch (request.kind) {
        case service::RequestKind::kMeasure:
            measurementTag = request.tag;
            measureAccumulator.start(request.count);
            break;
        case service::RequestKind::kReadEeprom:
            eepromTag = request.tag;
            if (!eepromReader.start(request.address, request.length)) {
                eepromReader.abort();  // range already checked by the parser
            }
            break;
        case service::RequestKind::kCancel: cancelServiceRequest(request.tag); break;
    }
}

void drainServiceRequests() {
    service::Request request{};
    while (xQueueReceive(app::serviceRequestQueue, &request, 0) == pdTRUE) {
        startServiceRequest(request);
    }
}

void sendEepromResult(senm3dx::EepromReader::Failure failure) {
    serviceResult.kind = service::ResultKind::kEeprom;
    serviceResult.tag = eepromTag;
    serviceResult.eepromFailure = failure;
    serviceResult.address = eepromReader.address();
    serviceResult.length = static_cast<uint16_t>(eepromReader.length());
    memcpy(serviceResult.bytes, eepromReader.bytes(), eepromReader.length());
    sendServiceResult();
}

// `isEepromFree`: no other EEPROM frame this cycle (identification, DBG:RAW), so this cycle
// has at most one EEPROM read. Without an operational sensor the read ends at once.
void advanceEepromReader(uint8_t status, bool isEepromFree) {
    const bool isOperational = sensorLink.isOperational();
    if (!eepromReader.isRunning() || (isOperational && !isEepromFree)) {
        return;
    }
    using Step = senm3dx::EepromReader::Step;
    const Step step = eepromReader.runCycle(sensor, status, isOperational);
    if (step == Step::kDone) {
        sendEepromResult(senm3dx::EepromReader::Failure::kNone);
    } else if (step == Step::kFailed) {
        sendEepromResult(eepromReader.failure());
    }
}

void advanceMeasurement(const senm3dx::RawSample& raw, const senm3dx::ChannelState& sampleState, bool isValid) {
    if (!measureAccumulator.isRunning()) {
        return;
    }
    const conversion::MeasureEnd end = measureAccumulator.add(raw, sampleState, sensorLink.isOperational(), isValid);
    if (end == conversion::MeasureEnd::kRunning) {
        return;
    }
    serviceResult.kind = service::ResultKind::kMeasure;
    serviceResult.tag = measurementTag;
    serviceResult.measure = measureAccumulator.takeResult(coefficients);
    sendServiceResult();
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

void exchangeProcessData(const senm3dx::RawSample& raw, const senm3dx::ChannelState& sampleState,
                         const conversion::Measurement& measurement, bool isValid) {
    ecat_pdo::InputData data{};
    data.measurement = measurement;
    data.raw = raw;
    data.sampleCounter = sampleCounter;
    data.state = sampleState;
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

void publishSnapshot(const senm3dx::RawSample& raw, const senm3dx::ChannelState& sampleState,
                     const conversion::Measurement& measurement, bool isValid) {
    snapshot.isDataValid = isValid;
    snapshot.measurement = measurement;
    snapshot.raw = raw;
    snapshot.state = sampleState;
    snapshot.linkState = sensorLink.state();
    snapshot.ecatStatus = ecatStatus;
    snapshot.deviceFlags = inputImage[ecat_pdo::kOffDeviceFlags];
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
    bool isEepromFree = sensorLink.isOperational();  // identifying reads the EEPROM itself
#ifdef SENM3DX_DEBUG
    if (app::requestRawDump.exchange(false)) {
        dumpRawFrames();
        isEepromFree = false;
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
    drainServiceRequests();
    advanceEepromReader(link.sample.status, isEepromFree);

    drainCommandQueue();
    const bool isOperational = sensorLink.isOperational();
    const arbiter::CycleResult result = commandArbiter.runCycle(isOperational, link.sample.status);

    // The sample is converted, packed and published with the state it was read with
    // (result.sampleState); a write in this cycle applies from the next sample on.
    const bool isValid = isOperational && link.isPlausible && result.isSampleValid;
    const conversion::Measurement measurement =
        conversion::convert(coefficients, link.sample, result.sampleState, isValid);
    envelopes.add(measurement, isValid);
    advanceMeasurement(link.sample, result.sampleState, isValid);
#ifdef SENM3DX_DEBUG
    traceSample(isValid, !result.isSampleValid);
#endif

    exchangeProcessData(link.sample, result.sampleState, measurement, isValid);
    // After packing: CmdAck reaches the image together with the state the command left,
    // which is the next cycle's sampleState.
    handleOutcome(result.outcome);
    ++sampleCounter;
    ++snapshot.sampleCount;
    publishSnapshot(link.sample, result.sampleState, measurement, isValid);
}

// `isOperational`: sensor link state at the start of the cycle (overrun phase).
void recordTiming(uint32_t pendingTicks, uint32_t cycleUs, bool isOperational) {
    snapshot.lastCycleUs = cycleUs;
    if (cycleUs > snapshot.maxCycleUs) {
        snapshot.maxCycleUs = cycleUs;
    }
    if (overrunCounter.record(pendingTicks, cycleUs, isOperational) == 0) {
        return;
    }
    snapshot.overruns = overrunCounter.counts();
    log(debug::Event::kOverrun, static_cast<int32_t>(snapshot.overruns.operational), static_cast<int32_t>(cycleUs),
        static_cast<int32_t>(snapshot.overruns.startup));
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
        const bool isOperationalAtStart = sensorLink.isOperational();
        runCycle();
        const uint32_t cycleUs = static_cast<uint32_t>(esp_timer_get_time() - startUs);
        recordTiming(pendingTicks, cycleUs, isOperationalAtStart);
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
