#include "plot.h"

#include <math.h>

#include "conversion_constants.h"

namespace ui {

void PlotHistory::clear() {
    start_ = 0;
    count_ = 0;
}

void PlotHistory::update(const conversion::Envelope& envelope, uint8_t axis, uint8_t gainCode) {
    if (axis != axis_ || gainCode != gainCode_) {
        clear();
        axis_ = axis;
        gainCode_ = gainCode;
        hasSequence_ = true;
        lastSequence_ = envelope.sequence;  // restart: only envelopes closed from now on
        return;
    }
    if (!hasSequence_ || envelope.sequence == lastSequence_) {
        return;
    }
    const uint32_t missed = envelope.sequence - lastSequence_ - 1;
    for (uint32_t i = 0; i < missed && i < kColumns; ++i) {
        append({true, 0.0f, 0.0f});
    }
    lastSequence_ = envelope.sequence;
    append({envelope.isEmpty[axis], envelope.min[axis], envelope.max[axis]});
}

void PlotHistory::append(const PlotColumn& column) {
    if (count_ < kColumns) {
        columns_[(start_ + count_) % kColumns] = column;
        ++count_;
        return;
    }
    columns_[start_] = column;
    start_ = (start_ + 1) % kColumns;
}

float plotFullScale(uint8_t gainCode) {
    return conversion::kFullScale[gainCode & 0x03];
}

int plotRow(float mT, uint8_t gainCode, int height) {
    const float fullScale = plotFullScale(gainCode);
    const float clipped = fminf(fmaxf(mT, -fullScale), fullScale);
    const float fromTop = (fullScale - clipped) / (2.0f * fullScale);  // 0 .. 1
    return static_cast<int>(lroundf(fromTop * static_cast<float>(height - 1)));
}

}  // namespace ui
