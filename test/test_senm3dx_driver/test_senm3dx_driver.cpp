#include <unity.h>

#include <string.h>

#include "../support/fake_senm3dx.h"
#include "senm3dx_driver.h"

using namespace senm3dx;

namespace {

fake::Senm3dx chip;
Driver driver(chip);

}  // namespace

void setUp() {
    chip = fake::Senm3dx();
    driver.setInjectImplausibleFrames(false);
}
void tearDown() {}

void test_burst_reads_logical_axes() {
    chip.setAdc(1000, 2000, 3000, 23777);
    chip.reg[0x3F] = 0x00;
    RawSample s{};
    TEST_ASSERT_TRUE(driver.readBurst(s));
    TEST_ASSERT_EQUAL(1000, s.axis[kAxisX]);
    TEST_ASSERT_EQUAL(2000, s.axis[kAxisY]);
    TEST_ASSERT_EQUAL(3000, s.axis[kAxisZ]);
    TEST_ASSERT_EQUAL(23777, s.temperature);
    TEST_ASSERT_EQUAL(1, chip.burstReads);
}

void test_burst_absent_sensor_implausible() {
    chip.present = false;
    RawSample s{};
    TEST_ASSERT_FALSE(driver.readBurst(s));
    chip.absentFill = 0xFF;
    TEST_ASSERT_FALSE(driver.readBurst(s));
}

void test_fault_injection() {
    RawSample s{};
    driver.setInjectImplausibleFrames(true);
    TEST_ASSERT_FALSE(driver.readBurst(s));
    driver.setInjectImplausibleFrames(false);
    TEST_ASSERT_TRUE(driver.readBurst(s));
}

void test_read_channel_state() {
    chip.reg[0x0E] = 0xF0;  // X G3000, other bits set
    chip.reg[0x10] = 0x01;  // Y G1500
    chip.reg[0x0F] = 0x03;  // Z G15
    chip.reg[0x09] = 0x0A;  // chip bit1 = Z, temperature
    const ChannelState state = driver.readChannelState();
    TEST_ASSERT_EQUAL(kG3000, state.gain[kAxisX]);
    TEST_ASSERT_EQUAL(kG1500, state.gain[kAxisY]);
    TEST_ASSERT_EQUAL(kG15, state.gain[kAxisZ]);
    TEST_ASSERT_EQUAL_HEX8(axisBit(kAxisZ), state.enableMask);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_set_gain_preserves_other_bits() {
    chip.reg[0x0E] = 0xFC;  // X: extra bits set, G3000
    TEST_ASSERT_EQUAL(kG150, driver.setGain(kAxisX, kG150));
    TEST_ASSERT_EQUAL_HEX8(0xFE, chip.reg[0x0E]);
    TEST_ASSERT_EQUAL(1, chip.writes.size());
}

void test_set_gain_y_writes_y_register() {
    driver.setGain(kAxisY, kG15);
    TEST_ASSERT_EQUAL(1, chip.writes.size());
    TEST_ASSERT_EQUAL_HEX8(0x10, chip.writes[0].first);
}

void test_set_gain_reports_read_back() {
    chip.ignoreWrites = true;
    chip.reg[0x0F] = 0x02;
    TEST_ASSERT_EQUAL(kG150, driver.setGain(kAxisZ, kG3000));
}

void test_set_channel_enable_keeps_temperature() {
    chip.reg[0x09] = 0x8F;  // two-phase spinning bit 7 set
    TEST_ASSERT_EQUAL_HEX8(axisBit(kAxisX) | axisBit(kAxisZ),
                           driver.setChannelEnable(axisBit(kAxisX) | axisBit(kAxisZ)));
    TEST_ASSERT_EQUAL_HEX8(0x8B, chip.reg[0x09]);
}

void test_eeprom_read_ack_positions() {
    chip.eeprom[0x80] = 0x4D;
    for (size_t ackIndex = 2; ackIndex <= 17; ++ackIndex) {
        chip.eepromAckIndex = ackIndex;
        uint8_t value = 0;
        TEST_ASSERT_TRUE(driver.readEeprom(0x180, value));
        TEST_ASSERT_EQUAL_HEX8(0x4D, value);
    }
}

void test_eeprom_read_without_ack_fails() {
    chip.eepromAcks = false;
    uint8_t value = 0;
    TEST_ASSERT_FALSE(driver.readEeprom(0x1F8, value));
}

void test_no_eeprom_write_ever() {
    RawSample s{};
    uint8_t value = 0;
    driver.readBurst(s);
    driver.readChannelState();
    driver.readEeprom(0x180, value);
    driver.setGain(kAxisX, kG15);
    driver.setChannelEnable(0x00);
    TEST_ASSERT_EQUAL(0, chip.eepromWriteAttempts);
    TEST_ASSERT_EQUAL(0, chip.unknownCommands);
}

// The debug-build write counter sees every write frame and nothing else (native tests
// build with SENM3DX_DEBUG).
void test_write_frame_counter_counts_writes_only() {
    const uint32_t before = driver.writeFrames();
    RawSample s{};
    uint8_t value = 0;
    uint8_t rx[16] = {};
    driver.readBurst(s);
    driver.readChannelState();
    driver.readEeprom(0x180, value);
    driver.readBurstFrame(rx, sizeof(rx));
    TEST_ASSERT_EQUAL_UINT32(before, driver.writeFrames());
    driver.setGain(kAxisX, kG15);
    driver.setChannelEnable(0x00);
    TEST_ASSERT_EQUAL_UINT32(before + 2, driver.writeFrames());
    TEST_ASSERT_EQUAL(2, chip.writes.size());
}

// --- diagnostic raw frames ---

void test_raw_burst_frame_beyond_temperature() {
    chip.reg[0x3F] = 0x20;
    chip.setAdc(0x1234, 0x5678, 0x9ABC, 0x4DEF);
    chip.reg[0x48] = 0xAB;
    uint8_t rx[16] = {};
    driver.readBurstFrame(rx, sizeof(rx));
    TEST_ASSERT_EQUAL_HEX8(0x20, rx[3]);
    TEST_ASSERT_EQUAL_HEX8(0x34, rx[4]);   // X LSB
    TEST_ASSERT_EQUAL_HEX8(0xBC, rx[6]);   // chip order: Z after X
    TEST_ASSERT_EQUAL_HEX8(0xAB, rx[12]);  // register 0x48
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_raw_eeprom_frame_shows_late_ack() {
    chip.eeprom[0xF8] = 0x5C;
    chip.eepromAckIndex = 30;  // beyond the normal scan window
    uint8_t rx[64] = {};
    driver.readEepromFrame(0x1F8, rx, sizeof(rx));
    TEST_ASSERT_EQUAL_HEX8(0xA5, rx[30]);
    TEST_ASSERT_EQUAL_HEX8(0x5C, rx[31]);
    uint8_t value = 0;
    TEST_ASSERT_FALSE(driver.readEeprom(0x1F8, value));  // the normal read misses it
    TEST_ASSERT_EQUAL(0, chip.writes.size());
    TEST_ASSERT_EQUAL(0, chip.eepromWriteAttempts);
}

void test_raw_frame_length_capped() {
    uint8_t rx[80];
    memset(rx, 0x77, sizeof(rx));
    driver.readEepromFrame(0x1F8, rx, sizeof(rx));
    TEST_ASSERT_EQUAL_HEX8(0x77, rx[64]);  // only 64 bytes transferred
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_burst_reads_logical_axes);
    RUN_TEST(test_burst_absent_sensor_implausible);
    RUN_TEST(test_fault_injection);
    RUN_TEST(test_read_channel_state);
    RUN_TEST(test_set_gain_preserves_other_bits);
    RUN_TEST(test_set_gain_y_writes_y_register);
    RUN_TEST(test_set_gain_reports_read_back);
    RUN_TEST(test_set_channel_enable_keeps_temperature);
    RUN_TEST(test_eeprom_read_ack_positions);
    RUN_TEST(test_eeprom_read_without_ack_fails);
    RUN_TEST(test_no_eeprom_write_ever);
    RUN_TEST(test_write_frame_counter_counts_writes_only);
    RUN_TEST(test_raw_burst_frame_beyond_temperature);
    RUN_TEST(test_raw_eeprom_frame_shows_late_ack);
    RUN_TEST(test_raw_frame_length_capped);
    return UNITY_END();
}
