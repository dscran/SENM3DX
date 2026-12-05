#include <unity.h>

#include "../support/fake_senm3dx.h"
#include "eeprom_dump.h"

using senm3dx::EepromDump;
using Step = senm3dx::EepromDump::Step;

namespace {

fake::Senm3dx chip;
senm3dx::Driver driver(chip);
EepromDump dump;

uint8_t burstStatus() {
    senm3dx::RawSample sample{};
    driver.readBurst(sample);
    return sample.status;
}

}  // namespace

void setUp() {
    chip = fake::Senm3dx();
    for (size_t i = 0; i < senm3dx::kEepromSize; ++i) {
        chip.eeprom[i] = static_cast<uint8_t>(i * 7 + 3);
    }
    dump = EepromDump();
}
void tearDown() {}

void test_idle_does_nothing() {
    TEST_ASSERT_TRUE(dump.runCycle(driver, 0) == Step::kIdle);
    TEST_ASSERT_EQUAL(0, chip.eepromReads);
}

// All 256 addresses read exactly once, in order, one per cycle, without any write.
void test_reads_every_address_once_without_write() {
    dump.start();
    for (size_t cycle = 0; cycle < senm3dx::kEepromSize; ++cycle) {
        const int readsBefore = chip.eepromReads;
        const Step step = dump.runCycle(driver, burstStatus());
        TEST_ASSERT_EQUAL(readsBefore + 1, chip.eepromReads);
        TEST_ASSERT_TRUE(step == (cycle + 1 < senm3dx::kEepromSize ? Step::kRead : Step::kDone));
    }
    TEST_ASSERT_FALSE(dump.isRunning());
    TEST_ASSERT_EQUAL(senm3dx::kEepromSize, dump.count());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(chip.eeprom, dump.bytes(), senm3dx::kEepromSize);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
    TEST_ASSERT_EQUAL(0, chip.eepromWriteAttempts);
    TEST_ASSERT_TRUE(dump.runCycle(driver, 0) == Step::kIdle);
    TEST_ASSERT_EQUAL(static_cast<int>(senm3dx::kEepromSize), chip.eepromReads);
}

void test_no_read_while_busy() {
    dump.start();
    chip.setBusy(true);
    for (int i = 0; i < 10; ++i) {
        TEST_ASSERT_TRUE(dump.runCycle(driver, burstStatus()) == Step::kSkippedBusy);
    }
    TEST_ASSERT_EQUAL(0, chip.eepromReads);
    chip.setBusy(false);
    TEST_ASSERT_TRUE(dump.runCycle(driver, burstStatus()) == Step::kRead);
    TEST_ASSERT_EQUAL(1, chip.eepromReads);
}

void test_busy_stuck_fails() {
    dump.start();
    chip.setBusy(true);
    for (uint32_t i = 0; i < EepromDump::kBusyTimeoutCycles; ++i) {
        TEST_ASSERT_TRUE(dump.runCycle(driver, burstStatus()) == Step::kSkippedBusy);
    }
    TEST_ASSERT_TRUE(dump.runCycle(driver, burstStatus()) == Step::kFailed);
    TEST_ASSERT_TRUE(dump.failure() == EepromDump::Failure::kBusyTimeout);
    TEST_ASSERT_FALSE(dump.isRunning());
    TEST_ASSERT_EQUAL(0, chip.eepromReads);
}

void test_no_ack_fails_at_index() {
    dump.start();
    for (int i = 0; i < 5; ++i) {
        dump.runCycle(driver, burstStatus());
    }
    chip.eepromAcks = false;
    TEST_ASSERT_TRUE(dump.runCycle(driver, burstStatus()) == Step::kFailed);
    TEST_ASSERT_TRUE(dump.failure() == EepromDump::Failure::kNoAck);
    TEST_ASSERT_EQUAL(5, dump.count());
    TEST_ASSERT_FALSE(dump.isRunning());
}

void test_restart_reads_from_the_beginning() {
    dump.start();
    dump.runCycle(driver, 0);
    dump.abort();
    TEST_ASSERT_TRUE(dump.runCycle(driver, 0) == Step::kIdle);
    dump.start();
    TEST_ASSERT_EQUAL(0, dump.count());
    dump.runCycle(driver, 0);
    TEST_ASSERT_EQUAL_HEX8(chip.eeprom[0], dump.bytes()[0]);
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
    RUN_TEST(test_reads_every_address_once_without_write);
    RUN_TEST(test_no_read_while_busy);
    RUN_TEST(test_busy_stuck_fails);
    RUN_TEST(test_no_ack_fails_at_index);
    RUN_TEST(test_restart_reads_from_the_beginning);
    RUN_TEST(test_byte_sum_wraps);
    RUN_TEST(test_expected_checksum_makes_sum_zero);
    RUN_TEST(test_expected_checksum_zero_when_sum_already_zero);
    return UNITY_END();
}
