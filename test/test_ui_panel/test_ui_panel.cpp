#include <unity.h>

#include "panel.h"

using ui::Page;
using ui::Panel;

void setUp() {}
void tearDown() {}

void test_power_up() {
    Panel panel;
    TEST_ASSERT_TRUE(panel.page() == Page::kField);
    TEST_ASSERT_EQUAL(senm3dx::kAxisX, panel.selectedAxis());
}

void test_page_cycle() {
    Panel panel;
    const Page expected[] = {Page::kRaw, Page::kPlot, Page::kInfo, Page::kField};
    for (Page page : expected) {
        panel.onPageButton();
        TEST_ASSERT_TRUE(panel.page() == page);
    }
}

void test_axis_cycle() {
    Panel panel;
    panel.onAxisButton(true);
    TEST_ASSERT_EQUAL(senm3dx::kAxisY, panel.selectedAxis());
    panel.onAxisButton(true);
    TEST_ASSERT_EQUAL(senm3dx::kAxisZ, panel.selectedAxis());
    panel.onAxisButton(true);
    TEST_ASSERT_EQUAL(senm3dx::kAxisX, panel.selectedAxis());
}

void test_gain_button_sends_command() {
    Panel panel;
    TEST_ASSERT_TRUE(panel.onGainButton(true));
}

void test_info_page_ignores_axis_and_gain() {
    Panel panel;
    for (int i = 0; i < 3; ++i) panel.onPageButton();
    TEST_ASSERT_TRUE(panel.page() == Page::kInfo);
    TEST_ASSERT_FALSE(panel.onGainButton(true));
    panel.onAxisButton(true);
    TEST_ASSERT_EQUAL(senm3dx::kAxisX, panel.selectedAxis());
}

void test_no_sensor_ignores_axis_and_gain() {
    Panel panel;
    TEST_ASSERT_FALSE(panel.onGainButton(false));
    panel.onAxisButton(false);
    TEST_ASSERT_EQUAL(senm3dx::kAxisX, panel.selectedAxis());
    panel.onPageButton();  // page still works
    TEST_ASSERT_TRUE(panel.page() == Page::kRaw);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_power_up);
    RUN_TEST(test_page_cycle);
    RUN_TEST(test_axis_cycle);
    RUN_TEST(test_gain_button_sends_command);
    RUN_TEST(test_info_page_ignores_axis_and_gain);
    RUN_TEST(test_no_sensor_ignores_axis_and_gain);
    return UNITY_END();
}
