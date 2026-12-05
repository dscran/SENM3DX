#include <unity.h>

#include <vector>

#include "button.h"

namespace {

// Polls every 10 ms; returns the number of press events for a level sequence.
int pressesFor(const std::vector<bool>& levels) {
    ui::Button button;
    int presses = 0;
    for (bool level : levels) {
        presses += button.poll(level) ? 1 : 0;
    }
    return presses;
}

void append(std::vector<bool>& levels, bool level, int milliseconds) {
    for (int t = 0; t < milliseconds; t += 10) {
        levels.push_back(level);
    }
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_single_press() {
    std::vector<bool> levels;
    append(levels, false, 50);
    append(levels, true, 100);
    append(levels, false, 100);
    TEST_ASSERT_EQUAL(1, pressesFor(levels));
}

void test_bounce_on_press_and_release() {
    std::vector<bool> levels;
    append(levels, false, 50);
    for (int i = 0; i < 3; ++i) {  // 60 ms of contact bounce
        append(levels, true, 10);
        append(levels, false, 10);
    }
    append(levels, true, 150);
    for (int i = 0; i < 3; ++i) {
        append(levels, false, 10);
        append(levels, true, 10);
    }
    append(levels, false, 150);
    TEST_ASSERT_EQUAL(1, pressesFor(levels));
}

void test_hold_3s_is_one_action() {
    std::vector<bool> levels;
    append(levels, true, 3000);
    append(levels, false, 100);
    TEST_ASSERT_EQUAL(1, pressesFor(levels));
}

void test_two_presses_200ms_apart() {
    std::vector<bool> levels;
    append(levels, true, 100);   // press at t = 0
    append(levels, false, 100);
    append(levels, true, 100);   // press at t = 200 ms
    append(levels, false, 100);
    TEST_ASSERT_EQUAL(2, pressesFor(levels));
}

void test_event_when_press_detected() {
    ui::Button button;
    TEST_ASSERT_FALSE(button.poll(true));
    TEST_ASSERT_FALSE(button.poll(true));
    TEST_ASSERT_TRUE(button.poll(true));  // 3rd consecutive poll: 20-30 ms after the press
    TEST_ASSERT_FALSE(button.poll(true));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_single_press);
    RUN_TEST(test_bounce_on_press_and_release);
    RUN_TEST(test_hold_3s_is_one_action);
    RUN_TEST(test_two_presses_200ms_apart);
    RUN_TEST(test_event_when_press_detected);
    return UNITY_END();
}
