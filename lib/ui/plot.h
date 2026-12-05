// Trend plot history for the PLOT page (spec: front-panel PLOT page, plot scaling and
// reset; design D8): one column per closed 100 ms envelope, 120 columns = 12 s.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "envelope.h"

namespace ui {

struct PlotColumn {
    bool isEmpty;
    float min;
    float max;
};

class PlotHistory {
public:
    static constexpr size_t kColumns = 120;

    // Feed the latest closed envelope once per UI refresh. Clears the history when the
    // plotted axis or its gain changes; appends an empty column for every missed sequence
    // number so the time axis stays correct.
    void update(const conversion::Envelope& envelope, uint8_t axis, uint8_t gainCode);

    void clear();

    size_t size() const { return count_; }
    // Column `i` counted from the oldest (0) to the newest (size() - 1).
    const PlotColumn& column(size_t i) const { return columns_[(start_ + i) % kColumns]; }

private:
    void append(const PlotColumn& column);

    PlotColumn columns_[kColumns] = {};
    size_t start_ = 0;
    size_t count_ = 0;
    bool hasSequence_ = false;
    uint32_t lastSequence_ = 0;
    uint8_t axis_ = 0xFF;
    uint8_t gainCode_ = 0xFF;
};

// Full scale of the plot for a gain code (mT): 20, 40, 400, 4000.
float plotFullScale(uint8_t gainCode);

// Pixel row (0 = top = +full scale, height - 1 = bottom = -full scale); values outside the
// range are drawn at the edge.
int plotRow(float mT, uint8_t gainCode, int height);

}  // namespace ui
