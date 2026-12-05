// UI task state that the serial port and the debug verbs read or change. All of it lives
// in the UI task; nothing here is shared with the acquisition task.
#pragma once

#include <stdint.h>

#include "panel.h"

struct RenderStats {
    uint32_t count;  // display renders since boot
    uint32_t maxUs;  // longest render including the I2C transfer; reset by the A1/A3 check
};

struct UiAccess {
    ui::Panel& panel;           // page cycling during the A1/A3 check
    uint32_t& droppedCommands;  // panel commands dropped because the command queue was full
    RenderStats& renders;
};
