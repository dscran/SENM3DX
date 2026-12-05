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
#include "service.h"
#include "snapshot.h"
#include "ui_task.h"

namespace app {

QueueHandle_t commandQueue = nullptr;
QueueHandle_t snapshotQueue = nullptr;
QueueHandle_t serviceRequestQueue = nullptr;
QueueHandle_t serviceResultQueue = nullptr;
debug::Ring<kDebugRingCapacity> debugRing;
bool isEcatPresent = false;
esp_reset_reason_t resetReason = ESP_RST_UNKNOWN;

#ifdef SENM3DX_DEBUG
std::atomic<bool> injectImplausibleFrames{false};
std::atomic<bool> hangAcquisition{false};
std::atomic<bool> requestRawDump{false};
#endif

}  // namespace app

// Serial is started by the UI task (core 0); the banner and setup failures are logged there.
// EasyCAT's Init() prints before that and is not seen (Serial writes before begin() are no-ops).
void setup() {
    app::resetReason = esp_reset_reason();
    ui_task::initDisplay();
    app::isEcatPresent = ecat_port::init();

    app::commandQueue = xQueueCreate(app::kCommandQueueDepth, sizeof(arbiter::Command));
    app::snapshotQueue = xQueueCreate(1, sizeof(ui::Snapshot));
    const ui::Snapshot empty{};
    xQueueOverwrite(app::snapshotQueue, &empty);
    app::serviceRequestQueue = xQueueCreate(app::kServiceRequestQueueDepth, sizeof(service::Request));
    app::serviceResultQueue = xQueueCreate(1, sizeof(service::Result));

    acquisition::start();  // sensor bus (HSPI) init, task on core 1
    ui_task::start();
}

void loop() {
    vTaskDelete(nullptr);  // all work happens in the acquisition and UI tasks
}
