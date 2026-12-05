#include "panel.h"

namespace ui {

void Panel::onPageButton() {
    page_ = static_cast<Page>((static_cast<uint8_t>(page_) + 1) % kNumPages);
}

void Panel::onAxisButton(bool isSensorOperational) {
    if (acceptsAxisAndGain(isSensorOperational)) {
        axis_ = static_cast<uint8_t>((axis_ + 1) % senm3dx::kNumAxes);
    }
}

bool Panel::onGainButton(bool isSensorOperational) const {
    return acceptsAxisAndGain(isSensorOperational);
}

bool Panel::acceptsAxisAndGain(bool isSensorOperational) const {
    return isSensorOperational && page_ != Page::kInfo;
}

}  // namespace ui
