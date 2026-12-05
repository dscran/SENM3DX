// Objects shared between the acquisition task (core 1) and the UI task (core 0).
// The only shared surface: two FreeRTOS queues, the debug ring and, in debug builds, the
// fault-injection flags (design D1).
#pragma once

#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>

#include "debug_ring.h"

namespace app {

constexpr UBaseType_t kCommandQueueDepth = 8;  // UI -> acquisition, arbiter::Command
constexpr size_t kDebugRingCapacity = 64;

extern QueueHandle_t commandQueue;   // UI posts panel commands; full -> newest dropped
extern QueueHandle_t snapshotQueue;  // length 1: acquisition overwrites, UI peeks
extern debug::Ring<kDebugRingCapacity> debugRing;
extern bool isEcatPresent;           // set in setup() before the tasks start
extern esp_reset_reason_t resetReason;  // read once in setup()

#ifdef SENM3DX_DEBUG
// Fault injection, set from the serial console by the UI task.
extern std::atomic<bool> injectImplausibleFrames;
extern std::atomic<bool> hangAcquisition;
extern std::atomic<bool> requestRawDump;  // one raw burst + EEPROM frame into the debug ring
extern std::atomic<bool> requestEepromDump;  // all 256 sensor EEPROM bytes into the debug ring
#endif

}  // namespace app
