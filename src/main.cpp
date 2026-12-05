// SENM3Dx controller: wiring and startup (design D1, D9).
// Init order: display, EasyCAT, sensor bus, queues, tasks.
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "acquisition.h"
#include "app.h"
#include "arbiter.h"
#include "ecat_port.h"
#include "fw_version.h"
#include "reset_reason.h"
#include "snapshot.h"
#include "ui_task.h"

namespace app {

QueueHandle_t commandQueue = nullptr;
QueueHandle_t snapshotQueue = nullptr;
debug::Ring<kDebugRingCapacity> debugRing;
bool isEcatPresent = false;
esp_reset_reason_t resetReason = ESP_RST_UNKNOWN;

#ifdef SENM3DX_DEBUG
std::atomic<bool> injectImplausibleFrames{false};
std::atomic<bool> hangAcquisition{false};
std::atomic<bool> requestRawDump{false};
std::atomic<bool> requestEepromDump{false};
#endif

}  // namespace app

void setup() {
    Serial.begin(115200);
    app::resetReason = esp_reset_reason();
    Serial.printf("SENM3Dx controller %s, reset reason: %s\n", FW_VERSION, resetReasonLabel(app::resetReason));

    if (!ui_task::initDisplay()) {
        Serial.println("SSD1306 not found");
    }
    app::isEcatPresent = ecat_port::init();
    if (!app::isEcatPresent) {
        Serial.println("EasyCAT initialisation failed");
    }

    app::commandQueue = xQueueCreate(app::kCommandQueueDepth, sizeof(arbiter::Command));
    app::snapshotQueue = xQueueCreate(1, sizeof(ui::Snapshot));
    const ui::Snapshot empty{};
    xQueueOverwrite(app::snapshotQueue, &empty);

    acquisition::start();  // sensor bus (HSPI) init, task on core 1
    ui_task::start();
}

void loop() {
    vTaskDelete(nullptr);  // all work happens in the acquisition and UI tasks
}
