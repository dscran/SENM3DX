// Debug build: serial console of the UI task (design D12, docs/verification.md).
// Fault injection, diagnostics, reports and the CHECK commands. Runs in the UI task only.
#pragma once

#ifdef SENM3DX_DEBUG

#include <stdint.h>

#include "debug_ring.h"
#include "panel.h"

namespace debug_console {

struct RenderStats {
    uint32_t count;  // display renders since boot
    uint32_t maxUs;  // longest render including the I2C transfer; reset by the A1/A3 check
};

// UI task state the console reads or changes.
struct UiAccess {
    ui::Panel& panel;            // page cycling during the A1/A3 check
    uint32_t& droppedCommands;   // panel commands dropped because the queue was full
    RenderStats& renders;
};

// Call at every 10 ms button poll: reads serial commands and advances running checks.
void poll(UiAccess& ui);

// debug::Event::kEepromDump records from the debug ring; prints the table after the last row.
void onEepromDumpRecord(const debug::Record& record);

}  // namespace debug_console

#endif  // SENM3DX_DEBUG
