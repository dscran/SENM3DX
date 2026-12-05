// Serial service requests and results between the UI task and the acquisition task
// (serial-interface design S2). Requests: queue of depth 2, so a kCancel fits behind a
// running request. Results: queue of length 1, written with xQueueOverwrite; results carry
// the request tag, and the acquisition task sends none for a cancelled tag.
#pragma once

#include <stdint.h>

#include "arbiter.h"
#include "eeprom_reader.h"
#include "measure.h"
#include "sensor_types.h"

namespace service {

enum class RequestKind : uint8_t {
    kMeasure,     // MEAS? <count>
    kReadEeprom,  // EEPROM? / CAL? / DBG:EEPROM
    kCancel,      // ABORT: drop the running request `tag`, and the outcome of serial command `tag`
};

struct Request {
    RequestKind kind;
    uint8_t tag;
    uint16_t count;    // kMeasure
    uint16_t address;  // kReadEeprom
    uint16_t length;   // kReadEeprom
};

enum class ResultKind : uint8_t { kMeasure, kEeprom, kCommand };

struct Result {
    ResultKind kind;
    uint8_t tag;
    conversion::MeasureResult measure;           // kMeasure
    senm3dx::EepromReader::Failure eepromFailure;  // kEeprom: kNone when all bytes were read
    uint16_t address;                            // kEeprom
    uint16_t length;                             // kEeprom
    uint8_t bytes[senm3dx::kEepromSize];         // kEeprom
    arbiter::Failure commandFailure;             // kCommand (GAIN, CHEN)
    senm3dx::ChannelState state;                 // kCommand: read-back state after the command
};

}  // namespace service
