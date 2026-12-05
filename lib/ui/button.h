// Debounced push button (spec: front-panel "one action per press").
#pragma once

#include <stdint.h>

namespace ui {

class Button {
public:
    // A level must be seen on this many consecutive polls (10 ms apart) to be accepted.
    static constexpr uint8_t kStablePolls = 3;

    // `isPressedRaw`: current electrical level (already inverted for active-low buttons).
    // Returns true exactly once per press, when the press is accepted.
    bool poll(bool isPressedRaw) {
        if (isPressedRaw == isPressed_) {
            pendingPolls_ = 0;
            return false;
        }
        if (++pendingPolls_ < kStablePolls) {
            return false;
        }
        pendingPolls_ = 0;
        isPressed_ = isPressedRaw;
        return isPressed_;
    }

private:
    bool isPressed_ = false;
    uint8_t pendingPolls_ = 0;
};

}  // namespace ui
