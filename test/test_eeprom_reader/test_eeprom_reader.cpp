#include <unity.h>

#include "../support/fake_senm3dx.h"
#include "eeprom_reader.h"

using senm3dx::EepromReader;
using Step = senm3dx::EepromReader::Step;
using Failure = senm3dx::EepromReader::Failure;

namespace {

fake::Senm3dx chip;
senm3dx::Driver driver(chip);
EepromReader reader;

uint8_t burstStatus() {
    senm3dx::RawSample sample{};
    driver.readBurst(sample);
    return sample.status;
}

Step cycle(bool isOperational = true) {
    return reader.runCycle(driver, burstStatus(), isOperational);
}

}  // namespace

void setUp() {
    chip = fake::Senm3dx();
    for (size_t i = 0; i < senm3dx::kEepromSize; ++i) {
        chip.eeprom[i] = static_cast<uint8_t>(i * 7 + 3);
    }
    reader = EepromReader();
}
void tearDown() {}

void test_idle_does_nothing() {
    TEST_ASSERT_TRUE(cycle() == Step::kIdle);
    TEST_ASSERT_EQUAL(0, chip.eepromReads);
}

// All 256 addresses read exactly once, in order, one per cycle, without any write frame.
void test_full_range_read_once_without_write() {
    TEST_ASSERT_TRUE(reader.start(0x100, 256));
    for (size_t i = 0; i < senm3dx::kEepromSize; ++i) {
        const int readsBefore = chip.eepromReads;
        const Step step = cycle();
        TEST_ASSERT_EQUAL(readsBefore + 1, chip.eepromReads);
        TEST_ASSERT_TRUE(step == (i + 1 < senm3dx::kEepromSize ? Step::kRead : Step::kDone));
    }
    TEST_ASSERT_FALSE(reader.isRunning());
    TEST_ASSERT_EQUAL(senm3dx::kEepromSize, reader.count());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(chip.eeprom, reader.bytes(), senm3dx::kEepromSize);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
    TEST_ASSERT_EQUAL(0, chip.eepromWriteAttempts);
    TEST_ASSERT_TRUE(cycle() == Step::kIdle);
    TEST_ASSERT_EQUAL(static_cast<int>(senm3dx::kEepromSize), chip.eepromReads);
}

void test_partial_range_bytes_match() {
    TEST_ASSERT_TRUE(reader.start(0x180, 60));
    for (int i = 0; i < 59; ++i) {
        TEST_ASSERT_TRUE(cycle() == Step::kRead);
    }
    TEST_ASSERT_TRUE(cycle() == Step::kDone);
    TEST_ASSERT_EQUAL_HEX16(0x180, reader.address());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&chip.eeprom[0x80], reader.bytes(), 60);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_range_outside_eeprom_rejected() {
    TEST_ASSERT_FALSE(reader.start(0x1F0, 32));
    TEST_ASSERT_FALSE(reader.start(0xFF, 1));
    TEST_ASSERT_FALSE(reader.start(0x100, 0));
    TEST_ASSERT_FALSE(reader.isRunning());
    TEST_ASSERT_TRUE(reader.start(0x1FF, 1));
}

void test_busy_cycles_skipped() {
    reader.start(0x100, 4);
    chip.setBusy(true);
    for (int i = 0; i < 10; ++i) {
        TEST_ASSERT_TRUE(cycle() == Step::kSkippedBusy);
    }
    TEST_ASSERT_EQUAL(0, chip.eepromReads);
    chip.setBusy(false);
    TEST_ASSERT_TRUE(cycle() == Step::kRead);
    TEST_ASSERT_EQUAL(1, chip.eepromReads);
}

void test_busy_stuck_fails() {
    reader.start(0x100, 4);
    chip.setBusy(true);
    for (uint32_t i = 0; i < EepromReader::kBusyTimeoutCycles; ++i) {
        TEST_ASSERT_TRUE(cycle() == Step::kSkippedBusy);
    }
    TEST_ASSERT_TRUE(cycle() == Step::kFailed);
    TEST_ASSERT_TRUE(reader.failure() == Failure::kBusyTimeout);
    TEST_ASSERT_EQUAL(0, chip.eepromReads);
}

void test_abort_on_loss_of_operational_state() {
    reader.start(0x100, 10);
    cycle();
    cycle();
    TEST_ASSERT_TRUE(cycle(false) == Step::kFailed);
    TEST_ASSERT_TRUE(reader.failure() == Failure::kNotOperational);
    TEST_ASSERT_EQUAL(2, chip.eepromReads);
    TEST_ASSERT_FALSE(reader.isRunning());
}

void test_no_ack_fails_at_index() {
    reader.start(0x100, 256);
    for (int i = 0; i < 5; ++i) {
        cycle();
    }
    chip.eepromAcks = false;
    TEST_ASSERT_TRUE(cycle() == Step::kFailed);
    TEST_ASSERT_TRUE(reader.failure() == Failure::kNoAck);
    TEST_ASSERT_EQUAL(5, reader.count());
}

void test_restart_reads_from_the_beginning() {
    reader.start(0x100, 8);
    cycle();
    reader.abort();
    TEST_ASSERT_TRUE(cycle() == Step::kIdle);
    reader.start(0x110, 8);
    TEST_ASSERT_EQUAL(0, reader.count());
    cycle();
    TEST_ASSERT_EQUAL_HEX8(chip.eeprom[0x10], reader.bytes()[0]);
}

// --- sum and checksum ---

void test_byte_sum_wraps() {
    const uint8_t bytes[] = {0xFF, 0x02, 0x10};
    TEST_ASSERT_EQUAL_HEX8(0x11, senm3dx::byteSum(bytes, sizeof(bytes)));
}

void test_expected_checksum_makes_sum_zero() {
    uint8_t eeprom[senm3dx::kEepromSize] = {};
    eeprom[0x00] = 0x12;
    eeprom[0xFE] = senm3dx::kEepromKeyValid;
    eeprom[0xFF] = senm3dx::expectedChecksum(eeprom);
    TEST_ASSERT_EQUAL_HEX8(0x49, eeprom[0xFF]);  // -(0x12 + 0xA5) & 0xFF
    TEST_ASSERT_EQUAL_HEX8(0x00, senm3dx::byteSum(eeprom, sizeof(eeprom)));
}

// Datasheet formula 256 - sum % 256 gives 256 here; the byte must be 0.
void test_expected_checksum_zero_when_sum_already_zero() {
    uint8_t eeprom[senm3dx::kEepromSize] = {};
    eeprom[0x10] = 0x5B;
    eeprom[0xFE] = senm3dx::kEepromKeyValid;  // 0x5B + 0xA5 = 0x100
    TEST_ASSERT_EQUAL_HEX8(0x00, senm3dx::expectedChecksum(eeprom));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_idle_does_nothing);
    RUN_TEST(test_full_range_read_once_without_write);
    RUN_TEST(test_partial_range_bytes_match);
    RUN_TEST(test_range_outside_eeprom_rejected);
    RUN_TEST(test_busy_cycles_skipped);
    RUN_TEST(test_busy_stuck_fails);
    RUN_TEST(test_abort_on_loss_of_operational_state);
    RUN_TEST(test_no_ack_fails_at_index);
    RUN_TEST(test_restart_reads_from_the_beginning);
    RUN_TEST(test_byte_sum_wraps);
    RUN_TEST(test_expected_checksum_makes_sum_zero);
    RUN_TEST(test_expected_checksum_zero_when_sum_already_zero);
    return UNITY_END();
}
