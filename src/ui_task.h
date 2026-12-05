// UI task on core 0: buttons (10 ms), OLED pages (10 Hz), debug output (design D1).
#pragma once

#include <stdint.h>

namespace ui_task {

// Buttons, active low (external pull-ups).
constexpr uint8_t kPinAxisButton = 4;
constexpr uint8_t kPinGainButton = 17;
constexpr uint8_t kPinPageButton = 2;

// Initialises the display (I2C 400 kHz). Returns false if the SSD1306 does not answer;
// the UI then still runs buttons and debug output.
bool initDisplay();

void start();

}  // namespace ui_task
