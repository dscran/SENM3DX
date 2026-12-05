// UI task on core 0: buttons (10 ms), OLED pages (10 Hz), debug output (design D1).
#pragma once

namespace ui_task {

// Initialises the display (I2C 400 kHz). Returns false if the SSD1306 does not answer;
// the UI then still runs buttons and debug output.
bool initDisplay();

void start();

}  // namespace ui_task
