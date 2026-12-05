// Text formatting for the OLED pages (spec: front-panel). Pure, host-tested.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "calblock.h"
#include "sensor_link.h"

namespace ui {

// Field resolution per gain code: 3 decimals at G3000, 2 at G1500/G150, 1 at G15.
uint8_t fieldDecimals(uint8_t gainCode);

const char* gainLabel(uint8_t gainCode);  // "G3000", "G1500", "G150", "G15"
const char* calStatusLabel(calblock::Status status);
const char* linkStateLabel(senm3dx::LinkState state);
const char* linkFailureLabel(senm3dx::LinkFailure failure);
// "not conn." for INIT (no master has taken the slave further), else the ESM state.
const char* ecatStateLabel(bool isEcatPresent, uint8_t ecatStatus);

// Signed field value with the gain's resolution, e.g. "+1234.6"; dashes if NaN.
void formatField(char* out, size_t size, float mT, uint8_t gainCode);

struct AxisLine {
    bool isSelected;
    char axisName;
    bool isEnabled;
    float mT;  // NaN if not valid
    uint8_t gainCode;
    bool isOverrange;
};

// FIELD page line, 21 characters max: ">X +1234.6mT G15  !" or " Y        off".
void formatAxisLine(char* out, size_t size, const AxisLine& line);

// Days since 1970-01-01 -> "YYYY-MM-DD".
void formatDate(char* out, size_t size, uint32_t daysSinceEpoch);

// 6 chip ID bytes -> 12 hex digits.
void formatChipId(char* out, size_t size, const uint8_t* chipId, size_t length);

}  // namespace ui
