// Acquisition task: 1 ms timer tick on core 1, sensor + EtherCAT cycle (design D1, D12).
#pragma once

namespace acquisition {

// Initialises the sensor bus and starts the task pinned to core 1. The task allocates the
// 1 ms hardware timer itself, so its interrupt is serviced on core 1.
void start();

}  // namespace acquisition
