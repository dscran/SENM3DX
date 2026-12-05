// State published by the acquisition task for the UI task (design D1: queue of length 1,
// xQueueOverwrite / xQueuePeek).
#pragma once

#include <stdint.h>

#include "calblock.h"
#include "conversion.h"
#include "debug_stats.h"
#include "envelope.h"
#include "overruns.h"
#include "sensor_link.h"
#include "sensor_types.h"

namespace ui {

struct Snapshot {
    uint32_t sampleCount;  // 32-bit counterpart of SampleCounter
    bool isDataValid;
    conversion::Measurement measurement;
    senm3dx::RawSample raw;
    senm3dx::ChannelState state;
    senm3dx::LinkState linkState;
    uint8_t chipId[senm3dx::kChipIdLength];
    calblock::Status calStatus;
    uint16_t calDateDays;
    bool isAsicEepromInvalid;
    uint8_t ecatStatus;        // EasyCAT MainTask() result: ESM state, bit 7 watchdog
    uint8_t deviceFlags;       // DeviceFlags of the input image sent with this sample
    bool isEcatPresent;        // EasyCAT board initialised
    conversion::Envelope envelope;
    uint32_t panelErrors;      // panel commands that failed
    timing::Overruns overruns;  // per phase: sensor operational / startup
    uint32_t maxCycleUs;
    uint32_t lastCycleUs;
    uint32_t acqStackFreeBytes;
#ifdef SENM3DX_DEBUG
    debug::Counters counters;  // verification counters, printed by the serial console
#endif
};

}  // namespace ui
