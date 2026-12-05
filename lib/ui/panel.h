// Page and axis selection and the button rules (spec: front-panel). Pure, host-tested.
#pragma once

#include <stdint.h>

#include "sensor_types.h"

namespace ui {

enum class Page : uint8_t { kField, kRaw, kPlot, kInfo };
constexpr uint8_t kNumPages = 4;

class Panel {
public:
    Page page() const { return page_; }
    uint8_t selectedAxis() const { return axis_; }

    void onPageButton();
    // No effect on the INFO page or while the sensor is not operational.
    void onAxisButton(bool isSensorOperational);
    // Returns true if a CycleGain command for selectedAxis() is to be sent.
    bool onGainButton(bool isSensorOperational) const;

private:
    bool acceptsAxisAndGain(bool isSensorOperational) const;

    Page page_ = Page::kField;  // power-up: FIELD page, axis X
    uint8_t axis_ = senm3dx::kAxisX;
};

}  // namespace ui
