#include "ui_task.h"

#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <Wire.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "app.h"
#include "arbiter.h"
#include "button.h"
#include "format.h"
#include "fw_version.h"
#include "panel.h"
#include "plot.h"
#include "serial_port.h"
#include "snapshot.h"

namespace ui_task {
namespace {

constexpr int kScreenWidth = 128;
constexpr int kScreenHeight = 64;
constexpr uint8_t kScreenAddress = 0x3C;
constexpr uint32_t kI2cClockHz = 400000;
constexpr int kLineHeight = 8;

constexpr uint32_t kPollPeriodMs = 10;
constexpr uint32_t kPollsPerRender = 10;  // 10 Hz
constexpr uint32_t kRateWindowMs = 1000;
constexpr uint32_t kPanelErrorShowMs = 3000;

constexpr uint32_t kTaskStackBytes = 8192;
constexpr UBaseType_t kTaskPriority = 2;
constexpr BaseType_t kCore = 0;

constexpr int kPlotTop = 10;
constexpr int kPlotHeight = kScreenHeight - kPlotTop;
constexpr int kPlotLeft = kScreenWidth - static_cast<int>(ui::PlotHistory::kColumns);

const char kAxisNames[] = {'X', 'Y', 'Z'};

Adafruit_SSD1306 display(kScreenWidth, kScreenHeight, &Wire, -1, kI2cClockHz, kI2cClockHz);
bool isDisplayPresent = false;

ui::Panel panel;
ui::PlotHistory plot;
ui::Button axisButton;
ui::Button gainButton;
ui::Button pageButton;

ui::Snapshot snapshot{};
uint32_t droppedCommands = 0;

// Measured acquisition rate.
uint32_t rateWindowStartMs = 0;
uint32_t rateWindowStartCount = 0;
uint32_t measuredRateHz = 0;

uint32_t lastPanelErrors = 0;
uint32_t panelErrorUntilMs = 0;

RenderStats renderStats{};
UiAccess uiAccess{panel, droppedCommands, renderStats};

bool isSensorOperational() {
    return snapshot.linkState == senm3dx::LinkState::kOperational;
}

bool isPressed(uint8_t pin) {
    return digitalRead(pin) == LOW;  // active low
}

void postCycleGain() {
    const arbiter::Command command = arbiter::panelCycleGain(panel.selectedAxis());
    if (xQueueSend(app::commandQueue, &command, 0) != pdTRUE) {
        ++droppedCommands;  // queue full: newest command dropped
    }
}

// Debug builds log every debounced press, so presses nobody made show up on the console.
void reportPress(const char* button) {
#ifdef SENM3DX_DEBUG
    serial_port::log("button press: %s", button);
#else
    (void)button;
#endif
}

void pollButtons() {
    if (pageButton.poll(isPressed(kPinPageButton))) {
        reportPress("page");
        panel.onPageButton();
    }
    if (axisButton.poll(isPressed(kPinAxisButton))) {
        reportPress("axis");
        panel.onAxisButton(isSensorOperational());
    }
    if (gainButton.poll(isPressed(kPinGainButton))) {
        reportPress("gain");
        if (panel.onGainButton(isSensorOperational())) {
            postCycleGain();
        }
    }
}

void printLine(int row, const char* text) {
    display.setCursor(0, row * kLineHeight);
    display.print(text);
}

void printLinef(int row, const char* format, ...) __attribute__((format(printf, 2, 3)));
void printLinef(int row, const char* format, ...) {
    char text[32];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    printLine(row, text);
}

const char* ecatLabel() {
    return ui::ecatStateLabel(snapshot.isEcatPresent, snapshot.ecatStatus);
}

void renderStatusFooter(int row) {
    if (millis() < panelErrorUntilMs) {
        printLine(row, "GAIN CHANGE FAILED");
        return;
    }
    printLinef(row, "ECAT %-9s cal %s", ecatLabel(), ui::calStatusLabel(snapshot.calStatus));
}

void renderNoSensor() {
    display.setTextSize(2);
    display.setCursor(4, 8);
    display.print("NO SENSOR");
    display.setTextSize(1);
    printLinef(4, "sensor: %s", ui::linkStateLabel(snapshot.linkState));
    printLinef(6, "ECAT %s", ecatLabel());
}

bool isAxisOverrange(size_t axis) {
    return (snapshot.measurement.overrangeMask & senm3dx::axisBit(axis)) != 0;
}

void renderField() {
    for (size_t axis = 0; axis < senm3dx::kNumAxes; ++axis) {
        const ui::AxisLine line{axis == panel.selectedAxis(), kAxisNames[axis], snapshot.state.isEnabled(axis),
                                snapshot.measurement.field[axis], snapshot.state.gain[axis], isAxisOverrange(axis)};
        char text[32];
        ui::formatAxisLine(text, sizeof(text), line);
        printLine(static_cast<int>(axis), text);
    }
    if (snapshot.isDataValid) {
        printLinef(4, "T %+.1f C", static_cast<double>(snapshot.measurement.temperature));
    } else {
        printLine(4, "T ----- C");
    }
    renderStatusFooter(7);
}

void renderRaw() {
    for (size_t axis = 0; axis < senm3dx::kNumAxes; ++axis) {
        const char marker = axis == panel.selectedAxis() ? '>' : ' ';
        if (!snapshot.state.isEnabled(axis)) {
            printLinef(static_cast<int>(axis), "%c%c   off", marker, kAxisNames[axis]);
            continue;
        }
        printLinef(static_cast<int>(axis), "%c%c %5u   %s", marker, kAxisNames[axis], snapshot.raw.axis[axis],
                   ui::gainLabel(snapshot.state.gain[axis]));
    }
    printLinef(4, " T %5u", snapshot.raw.temperature);
    printLinef(5, " status 0x%02X", snapshot.raw.status);
    renderStatusFooter(7);
}

void renderPlot() {
    const uint8_t axis = panel.selectedAxis();
    const uint8_t gain = snapshot.state.gain[axis];
    if (!snapshot.state.isEnabled(axis)) {
        printLinef(0, "%c off", kAxisNames[axis]);
        printLine(3, "  axis is off");
        return;
    }
    char value[16];
    ui::formatField(value, sizeof(value), snapshot.measurement.field[axis], gain);
    printLinef(0, "%c %-5s %smT", kAxisNames[axis], ui::gainLabel(gain), value);

    const int zeroRow = kPlotTop + ui::plotRow(0.0f, gain, kPlotHeight);
    for (int x = kPlotLeft; x < kScreenWidth; x += 4) {
        display.drawPixel(x, zeroRow, SSD1306_WHITE);
    }
    for (size_t i = 0; i < plot.size(); ++i) {
        const ui::PlotColumn& column = plot.column(i);
        if (column.isEmpty) {
            continue;
        }
        const int top = kPlotTop + ui::plotRow(column.max, gain, kPlotHeight);
        const int bottom = kPlotTop + ui::plotRow(column.min, gain, kPlotHeight);
        display.drawFastVLine(kPlotLeft + static_cast<int>(i), top, bottom - top + 1, SSD1306_WHITE);
    }
}

void renderInfo() {
    char chipId[16];
    ui::formatChipId(chipId, sizeof(chipId), snapshot.chipId, senm3dx::kChipIdLength);
    printLinef(0, "ID %s", chipId);
    if (snapshot.calStatus == calblock::Status::kValid) {
        char date[12];
        ui::formatDate(date, sizeof(date), snapshot.calDateDays);
        printLinef(1, "Cal valid %s", date);
    } else {
        printLinef(1, "Cal %s", ui::calStatusLabel(snapshot.calStatus));
    }
    printLinef(2, "ASIC EEPROM %s", snapshot.isAsicEepromInvalid ? "INVALID" : "ok");
    printLinef(3, "ECAT %s", ecatLabel());
    printLinef(4, "Rate %lu Hz", static_cast<unsigned long>(measuredRateHz));
    printLinef(5, "FW %s", FW_VERSION);
    printLinef(6, "Ovr %lu+%lu max %luus", static_cast<unsigned long>(snapshot.overruns.operational),
               static_cast<unsigned long>(snapshot.overruns.startup), static_cast<unsigned long>(snapshot.maxCycleUs));
    printLinef(7, "Drop %lu stk %lu/%lu", static_cast<unsigned long>(droppedCommands),
               static_cast<unsigned long>(snapshot.acqStackFreeBytes),
               static_cast<unsigned long>(uxTaskGetStackHighWaterMark(nullptr)));
}

void updateDerivedState(uint32_t nowMs) {
    const uint8_t axis = panel.selectedAxis();
    plot.update(snapshot.envelope, axis, snapshot.state.isEnabled(axis) ? snapshot.state.gain[axis] : 0xFF);
    if (nowMs - rateWindowStartMs >= kRateWindowMs) {
        const uint32_t samples = snapshot.sampleCount - rateWindowStartCount;
        measuredRateHz = samples * 1000 / (nowMs - rateWindowStartMs);
        rateWindowStartMs = nowMs;
        rateWindowStartCount = snapshot.sampleCount;
    }
    if (snapshot.panelErrors != lastPanelErrors) {
        lastPanelErrors = snapshot.panelErrors;
        panelErrorUntilMs = nowMs + kPanelErrorShowMs;
    }
}

void renderFrame() {
    xQueuePeek(app::snapshotQueue, &snapshot, 0);
    updateDerivedState(millis());
    if (!isDisplayPresent) {
        return;
    }
    display.clearDisplay();
    display.setTextSize(1);
    const bool showsSensorData = panel.page() != ui::Page::kInfo;
    if (showsSensorData && !isSensorOperational()) {
        renderNoSensor();
    } else {
        switch (panel.page()) {
            case ui::Page::kField: renderField(); break;
            case ui::Page::kRaw: renderRaw(); break;
            case ui::Page::kPlot: renderPlot(); break;
            case ui::Page::kInfo: renderInfo(); break;
        }
    }
    display.display();
}

void render() {
    const int64_t startUs = esp_timer_get_time();
    renderFrame();
    const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - startUs);
    ++renderStats.count;
    if (us > renderStats.maxUs) {
        renderStats.maxUs = us;
    }
}

void taskMain(void*) {
    serial_port::begin(isDisplayPresent, app::isEcatPresent);  // UART interrupt on core 0
    TickType_t lastWake = xTaskGetTickCount();
    uint32_t polls = 0;
    for (;;) {
        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(kPollPeriodMs));
        pollButtons();
        if (++polls % kPollsPerRender == 0) {
            render();
        }
        serial_port::poll(uiAccess);
    }
}

}  // namespace

bool initDisplay() {
    pinMode(kPinAxisButton, INPUT);
    pinMode(kPinGainButton, INPUT);
    pinMode(kPinPageButton, INPUT);
    isDisplayPresent = display.begin(SSD1306_SWITCHCAPVCC, kScreenAddress);
    if (isDisplayPresent) {
        display.dim(true);
        display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
        display.clearDisplay();
        display.display();
    }
    return isDisplayPresent;
}

void start() {
    xTaskCreatePinnedToCore(taskMain, "ui", kTaskStackBytes, nullptr, kTaskPriority, nullptr, kCore);
}

}  // namespace ui_task
