#include <unity.h>

#include "plot.h"

using conversion::Envelope;
using ui::PlotHistory;

namespace {

Envelope envelope(uint32_t sequence, float min, float max, bool empty = false) {
    Envelope e{};
    e.sequence = sequence;
    for (int axis = 0; axis < 3; ++axis) {
        e.min[axis] = min;
        e.max[axis] = max;
        e.isEmpty[axis] = empty;
    }
    return e;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_starts_empty_and_appends_new_envelopes() {
    PlotHistory plot;
    plot.update(envelope(10, 0, 1), 0, 2);  // first call: (re)start, nothing drawn yet
    TEST_ASSERT_EQUAL(0, plot.size());
    plot.update(envelope(11, -1, 2), 0, 2);
    plot.update(envelope(11, -1, 2), 0, 2);  // same envelope again: no new column
    TEST_ASSERT_EQUAL(1, plot.size());
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, plot.column(0).min);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, plot.column(0).max);
}

void test_missed_sequences_become_empty_columns() {
    PlotHistory plot;
    plot.update(envelope(1, 0, 0), 0, 2);
    plot.update(envelope(2, 0, 1), 0, 2);
    plot.update(envelope(5, 0, 3), 0, 2);  // 3 and 4 missed (UI stalled)
    TEST_ASSERT_EQUAL(4, plot.size());
    TEST_ASSERT_FALSE(plot.column(0).isEmpty);
    TEST_ASSERT_TRUE(plot.column(1).isEmpty);
    TEST_ASSERT_TRUE(plot.column(2).isEmpty);
    TEST_ASSERT_EQUAL_FLOAT(3.0f, plot.column(3).max);
}

void test_invalid_interval_is_empty() {
    PlotHistory plot;
    plot.update(envelope(1, 0, 0), 1, 0);
    plot.update(envelope(2, 0, 0, true), 1, 0);
    TEST_ASSERT_TRUE(plot.column(0).isEmpty);
}

void test_ring_keeps_newest_120() {
    PlotHistory plot;
    plot.update(envelope(0, 0, 0), 0, 0);
    for (uint32_t seq = 1; seq <= 300; ++seq) {
        plot.update(envelope(seq, static_cast<float>(seq), static_cast<float>(seq)), 0, 0);
    }
    TEST_ASSERT_EQUAL(120, plot.size());
    TEST_ASSERT_EQUAL_FLOAT(181.0f, plot.column(0).min);
    TEST_ASSERT_EQUAL_FLOAT(300.0f, plot.column(119).min);
}

void test_large_gap_capped() {
    PlotHistory plot;
    plot.update(envelope(0, 0, 0), 0, 0);
    plot.update(envelope(1000, 1, 1), 0, 0);
    TEST_ASSERT_EQUAL(120, plot.size());
    TEST_ASSERT_TRUE(plot.column(118).isEmpty);
    TEST_ASSERT_FALSE(plot.column(119).isEmpty);
}

void test_clear_on_axis_or_gain_change() {
    PlotHistory plot;
    plot.update(envelope(1, 0, 0), 0, 2);
    plot.update(envelope(2, 0, 0), 0, 2);
    TEST_ASSERT_EQUAL(1, plot.size());
    plot.update(envelope(3, 0, 0), 0, 3);  // gain change
    TEST_ASSERT_EQUAL(0, plot.size());
    plot.update(envelope(4, 0, 0), 0, 3);
    TEST_ASSERT_EQUAL(1, plot.size());
    plot.update(envelope(5, 0, 0), 1, 3);  // axis change
    TEST_ASSERT_EQUAL(0, plot.size());
}

void test_full_scale_per_gain() {
    TEST_ASSERT_EQUAL_FLOAT(20.0f, ui::plotFullScale(0));
    TEST_ASSERT_EQUAL_FLOAT(40.0f, ui::plotFullScale(1));
    TEST_ASSERT_EQUAL_FLOAT(400.0f, ui::plotFullScale(2));
    TEST_ASSERT_EQUAL_FLOAT(4000.0f, ui::plotFullScale(3));
}

void test_pixel_scaling_and_clipping() {
    const int height = 49;
    TEST_ASSERT_EQUAL(0, ui::plotRow(400.0f, 2, height));
    TEST_ASSERT_EQUAL(48, ui::plotRow(-400.0f, 2, height));
    TEST_ASSERT_EQUAL(24, ui::plotRow(0.0f, 2, height));
    TEST_ASSERT_EQUAL(12, ui::plotRow(200.0f, 2, height));
    TEST_ASSERT_EQUAL(0, ui::plotRow(1000.0f, 2, height));    // clipped to the top edge
    TEST_ASSERT_EQUAL(48, ui::plotRow(-5000.0f, 3, height));  // beyond -4000: bottom edge
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_starts_empty_and_appends_new_envelopes);
    RUN_TEST(test_missed_sequences_become_empty_columns);
    RUN_TEST(test_invalid_interval_is_empty);
    RUN_TEST(test_ring_keeps_newest_120);
    RUN_TEST(test_large_gap_capped);
    RUN_TEST(test_clear_on_axis_or_gain_change);
    RUN_TEST(test_full_scale_per_gain);
    RUN_TEST(test_pixel_scaling_and_clipping);
    return UNITY_END();
}
