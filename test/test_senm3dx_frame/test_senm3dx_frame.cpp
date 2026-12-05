#include <unity.h>

#include <string.h>

#include "senm3dx_frame.h"

using namespace senm3dx;
using namespace senm3dx::frame;

namespace {

// Burst response: 3 header bytes, then STATUS, X, Z, Y, T (LSB first).
void makeBurst(uint8_t* rx, uint8_t status, uint16_t x, uint16_t z, uint16_t y, uint16_t t) {
    const uint8_t frame[kBurstFrameLength] = {
        0x00, 0x00, 0x00, status,
        static_cast<uint8_t>(x), static_cast<uint8_t>(x >> 8),
        static_cast<uint8_t>(z), static_cast<uint8_t>(z >> 8),
        static_cast<uint8_t>(y), static_cast<uint8_t>(y >> 8),
        static_cast<uint8_t>(t), static_cast<uint8_t>(t >> 8),
    };
    memcpy(rx, frame, sizeof(frame));
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_burst_maps_chip_order_to_logical_axes() {
    uint8_t rx[kBurstFrameLength];
    makeBurst(rx, 0x20, 0x1234, 0x5678, 0x9ABC, 0x4DEF);
    const RawSample s = decodeBurst(rx);
    TEST_ASSERT_EQUAL_HEX8(0x20, s.status);
    TEST_ASSERT_EQUAL_HEX16(0x1234, s.axis[kAxisX]);
    TEST_ASSERT_EQUAL_HEX16(0x9ABC, s.axis[kAxisY]);
    TEST_ASSERT_EQUAL_HEX16(0x5678, s.axis[kAxisZ]);
    TEST_ASSERT_EQUAL_HEX16(0x4DEF, s.temperature);
}

void test_burst_read_frame() {
    uint8_t tx[kBurstFrameLength];
    memset(tx, 0x55, sizeof(tx));
    buildRegisterRead(tx, sizeof(tx), kRegStatus);
    TEST_ASSERT_EQUAL_HEX8(0x80, tx[0]);
    TEST_ASSERT_EQUAL_HEX8(0x3F, tx[1]);
    for (size_t i = 2; i < sizeof(tx); ++i) {
        TEST_ASSERT_EQUAL_HEX8(0x00, tx[i]);
    }
}

void test_plausible_burst() {
    uint8_t rx[kBurstFrameLength];
    makeBurst(rx, 0x00, 32768, 32768, 32768, 23777);
    TEST_ASSERT_TRUE(isPlausibleBurst(rx));
}

void test_reserved_status_bits_implausible() {
    uint8_t rx[kBurstFrameLength];
    makeBurst(rx, 0x40, 32768, 32768, 32768, 23777);
    TEST_ASSERT_FALSE(isPlausibleBurst(rx));
    makeBurst(rx, 0x80, 32768, 32768, 32768, 23777);
    TEST_ASSERT_FALSE(isPlausibleBurst(rx));
}

void test_all_zero_and_all_ff_implausible() {
    uint8_t rx[kBurstFrameLength] = {};
    TEST_ASSERT_FALSE(isPlausibleBurst(rx));
    memset(rx, 0xFF, sizeof(rx));
    TEST_ASSERT_FALSE(isPlausibleBurst(rx));
}

void test_header_bytes_ignored_for_plausibility() {
    uint8_t rx[kBurstFrameLength];
    makeBurst(rx, 0x00, 0, 0, 0, 0);
    rx[0] = rx[1] = rx[2] = 0xFF;
    TEST_ASSERT_FALSE(isPlausibleBurst(rx));  // data bytes are all zero
}

void test_eeprom_read_frame() {
    uint8_t tx[kEepromFrameLength];
    buildEepromRead(tx, 0x80);
    TEST_ASSERT_EQUAL_HEX8(0x81, tx[0]);
    TEST_ASSERT_EQUAL_HEX8(0x80, tx[1]);
    TEST_ASSERT_EQUAL(19, kEepromFrameLength);
}

void test_eeprom_ack_earliest() {
    uint8_t rx[kEepromFrameLength] = {};
    rx[2] = 0xA5;
    rx[3] = 0x4D;
    uint8_t value = 0;
    TEST_ASSERT_TRUE(decodeEepromRead(rx, value));
    TEST_ASSERT_EQUAL_HEX8(0x4D, value);
}

void test_eeprom_ack_latest() {
    uint8_t rx[kEepromFrameLength] = {};
    rx[17] = 0xA5;  // 16th scanned byte
    rx[18] = 0x33;
    uint8_t value = 0;
    TEST_ASSERT_TRUE(decodeEepromRead(rx, value));
    TEST_ASSERT_EQUAL_HEX8(0x33, value);
}

void test_eeprom_data_a5_after_ack() {
    uint8_t rx[kEepromFrameLength] = {};
    rx[4] = 0xA5;
    rx[5] = 0xA5;  // data byte equal to the acknowledge value
    uint8_t value = 0;
    TEST_ASSERT_TRUE(decodeEepromRead(rx, value));
    TEST_ASSERT_EQUAL_HEX8(0xA5, value);
}

void test_eeprom_no_ack() {
    uint8_t rx[kEepromFrameLength] = {};
    rx[0] = rx[1] = 0xA5;  // before the earliest acknowledge position: ignored
    uint8_t value = 0x77;
    TEST_ASSERT_FALSE(decodeEepromRead(rx, value));
    TEST_ASSERT_EQUAL_HEX8(0x77, value);
}

void test_gain_write_preserves_other_bits() {
    TEST_ASSERT_EQUAL_HEX8(0xFE, gainCtrlValue(0xFC, 2));
    TEST_ASSERT_EQUAL_HEX8(0xA4, gainCtrlValue(0xA7, 0));
    TEST_ASSERT_EQUAL_HEX8(0x03, gainCtrlValue(0x00, 3));
    TEST_ASSERT_EQUAL_HEX8(0x01, gainCtrlValue(0x00, 0x05));  // only bits 1:0 of the code
    TEST_ASSERT_EQUAL(2, gainCodeOf(0xFE));
}

void test_channel_write_maps_logical_to_chip_bits() {
    // logical bit0 X, bit1 Y, bit2 Z -> chip bit0 X, bit1 Z, bit2 Y
    TEST_ASSERT_EQUAL_HEX8(0x09, channelCtrlValue(0x00, axisBit(kAxisX)));
    TEST_ASSERT_EQUAL_HEX8(0x0C, channelCtrlValue(0x00, axisBit(kAxisY)));
    TEST_ASSERT_EQUAL_HEX8(0x0A, channelCtrlValue(0x00, axisBit(kAxisZ)));
}

void test_channel_write_preserves_other_bits() {
    TEST_ASSERT_EQUAL_HEX8(0xF8, channelCtrlValue(0xFF, 0x00));
    TEST_ASSERT_EQUAL_HEX8(0xAD, channelCtrlValue(0xA0, axisBit(kAxisX) | axisBit(kAxisY)));
}

void test_temperature_stays_enabled() {
    TEST_ASSERT_EQUAL_HEX8(0x08, channelCtrlValue(0x00, 0x00));
    TEST_ASSERT_EQUAL_HEX8(0x0D, channelCtrlValue(0x07, axisBit(kAxisX) | axisBit(kAxisY)));  // Y off -> Z bit clear
}

void test_logical_mask_from_chip() {
    TEST_ASSERT_EQUAL_HEX8(axisBit(kAxisX), logicalEnableMaskOf(0x01));
    TEST_ASSERT_EQUAL_HEX8(axisBit(kAxisZ), logicalEnableMaskOf(0x02));
    TEST_ASSERT_EQUAL_HEX8(axisBit(kAxisY), logicalEnableMaskOf(0x04));
    TEST_ASSERT_EQUAL_HEX8(kAllAxesMask, logicalEnableMaskOf(0xFF));
    for (uint8_t mask = 0; mask < 8; ++mask) {
        TEST_ASSERT_EQUAL_HEX8(mask, logicalEnableMaskOf(channelCtrlValue(0x00, mask)));
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_burst_maps_chip_order_to_logical_axes);
    RUN_TEST(test_burst_read_frame);
    RUN_TEST(test_plausible_burst);
    RUN_TEST(test_reserved_status_bits_implausible);
    RUN_TEST(test_all_zero_and_all_ff_implausible);
    RUN_TEST(test_header_bytes_ignored_for_plausibility);
    RUN_TEST(test_eeprom_read_frame);
    RUN_TEST(test_eeprom_ack_earliest);
    RUN_TEST(test_eeprom_ack_latest);
    RUN_TEST(test_eeprom_data_a5_after_ack);
    RUN_TEST(test_eeprom_no_ack);
    RUN_TEST(test_gain_write_preserves_other_bits);
    RUN_TEST(test_channel_write_maps_logical_to_chip_bits);
    RUN_TEST(test_channel_write_preserves_other_bits);
    RUN_TEST(test_temperature_stays_enabled);
    RUN_TEST(test_logical_mask_from_chip);
    return UNITY_END();
}
