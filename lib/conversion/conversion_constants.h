// Nominal coefficients and thresholds for field conversion (specs: field-conversion,
// sensor-calibration-block; design D4, D7).
#pragma once

#include <stdint.h>

#include "sensor_types.h"

namespace conversion {

constexpr float kAdcMidscale = 32768.0f;

// Nominal field sensitivity per gain code (counts/mT).
constexpr float kNominalSens[senm3dx::kNumGains] = {1000.0f, 550.0f, 60.0f, 6.0f};
constexpr float kSensUnit = 1e-5f;  // calibration block `sens` unit

// Nominal temperature (datasheet Table 11).
constexpr float kNominalTempZero = 19913.0f;  // counts at 0 degC
constexpr float kNominalTempSens = 168.0f;    // counts/degC
constexpr float kTempSensUnit = 0.01f;        // calibration block `temp_sens` unit

// Overrange (D7): raw at or beyond these counts. To be tuned once real saturation is observed.
constexpr uint16_t kOverrangeLow = 0x0100;
constexpr uint16_t kOverrangeHigh = 0xFF00;

// Plot full scale per gain code (mT), the nominal measurement range.
constexpr float kFullScale[senm3dx::kNumGains] = {20.0f, 40.0f, 400.0f, 4000.0f};

}  // namespace conversion
