#include <unity.h>

#include "debug_ring.h"

using debug::Event;
using debug::Record;

namespace {

Record record(uint32_t n) {
    return {n, Event::kLinkState, static_cast<int32_t>(n), 0, 0};
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_fifo_order() {
    debug::Ring<4> ring;
    TEST_ASSERT_TRUE(ring.push(record(1)));
    TEST_ASSERT_TRUE(ring.push(record(2)));
    Record r{};
    TEST_ASSERT_TRUE(ring.pop(r));
    TEST_ASSERT_EQUAL(1, r.sampleCounter);
    TEST_ASSERT_TRUE(ring.pop(r));
    TEST_ASSERT_EQUAL(2, r.sampleCounter);
    TEST_ASSERT_FALSE(ring.pop(r));
}

void test_wrap_around() {
    debug::Ring<4> ring;
    Record r{};
    for (uint32_t n = 0; n < 1000; ++n) {
        TEST_ASSERT_TRUE(ring.push(record(n)));
        TEST_ASSERT_TRUE(ring.pop(r));
        TEST_ASSERT_EQUAL(n, r.sampleCounter);
    }
    TEST_ASSERT_EQUAL(0, ring.dropped());
}

void test_overflow_drops_newest_and_counts() {
    debug::Ring<4> ring;
    for (uint32_t n = 0; n < 6; ++n) {
        ring.push(record(n));
    }
    TEST_ASSERT_EQUAL(2, ring.dropped());
    Record r{};
    for (uint32_t n = 0; n < 4; ++n) {
        TEST_ASSERT_TRUE(ring.pop(r));
        TEST_ASSERT_EQUAL(n, r.sampleCounter);  // oldest kept
    }
    TEST_ASSERT_FALSE(ring.pop(r));
    TEST_ASSERT_TRUE(ring.push(record(9)));  // space again after draining
}

void test_index_counter_wrap() {
    // head/tail are free-running uint32: exercise many full fill/drain rounds
    debug::Ring<8> ring;
    Record r{};
    for (uint32_t round = 0; round < 2000; ++round) {
        for (uint32_t i = 0; i < 8; ++i) TEST_ASSERT_TRUE(ring.push(record(i)));
        TEST_ASSERT_FALSE(ring.push(record(99)));
        for (uint32_t i = 0; i < 8; ++i) {
            TEST_ASSERT_TRUE(ring.pop(r));
            TEST_ASSERT_EQUAL(i, r.sampleCounter);
        }
    }
    TEST_ASSERT_EQUAL(2000, ring.dropped());
}

void test_frame_header_round_trip() {
    const int32_t header = debug::frameHeader(debug::RawFrame::kEeprom, 64, 56);
    TEST_ASSERT_TRUE(debug::frameKind(header) == debug::RawFrame::kEeprom);
    TEST_ASSERT_EQUAL(64, debug::frameLength(header));
    TEST_ASSERT_EQUAL(56, debug::frameOffset(header));
}

void test_pack_bytes_round_trip() {
    const uint8_t bytes[4] = {0x00, 0xA5, 0xFF, 0x12};
    const int32_t packed = debug::packBytes(bytes, 4);
    for (size_t i = 0; i < 4; ++i) {
        TEST_ASSERT_EQUAL_HEX8(bytes[i], debug::unpackByte(packed, i));
    }
    TEST_ASSERT_EQUAL_HEX8(0x00, debug::unpackByte(debug::packBytes(bytes + 1, 1), 1));  // count limits
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_fifo_order);
    RUN_TEST(test_wrap_around);
    RUN_TEST(test_overflow_drops_newest_and_counts);
    RUN_TEST(test_index_counter_wrap);
    RUN_TEST(test_frame_header_round_trip);
    RUN_TEST(test_pack_bytes_round_trip);
    return UNITY_END();
}
