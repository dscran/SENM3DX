#include <unity.h>

#include <cstring>
#include <optional>
#include <vector>

#include "../support/fake_senm3dx.h"
#include "../support/vector_files.h"
#include "sensor_link.h"

using namespace senm3dx;

namespace {

fake::Senm3dx chip;
Driver driver(chip);
std::optional<SensorLink> link;

constexpr uint8_t kChipId[kChipIdLength] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};
constexpr int kMaxCyclesToOperational = 100;

void loadSensorEeprom(const uint8_t* chipId, const char* calVector) {
    const std::vector<uint8_t> block =
        vectors::readBinary(std::string("test/vectors/calblock/") + calVector + ".bin");
    std::memcpy(&chip.eeprom[0x80], block.data(), block.size());
    std::memcpy(&chip.eeprom[0xF8], chipId, kChipIdLength);
}

int runUntilOperational() {
    for (int cycle = 1; cycle <= kMaxCyclesToOperational; ++cycle) {
        link->runCycle();
        if (link->isOperational()) {
            return cycle;
        }
    }
    return -1;
}

void runCycles(uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        link->runCycle();
    }
}

}  // namespace

void setUp() {
    chip = fake::Senm3dx();
    driver.setInjectImplausibleFrames(false);
    link.emplace(driver);
    loadSensorEeprom(kChipId, "valid");
}
void tearDown() {}

// --- probe ---

void test_probe_succeeds_without_writes() {
    TEST_ASSERT_TRUE(link->probe());
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_probe_fails_without_sensor() {
    chip.present = false;
    TEST_ASSERT_FALSE(link->probe());
    chip.absentFill = 0xFF;
    TEST_ASSERT_FALSE(link->probe());
}

void test_probe_fails_on_reserved_status_bits() {
    chip.reg[0x3F] = 0x40;
    TEST_ASSERT_FALSE(link->probe());
}

void test_probe_fails_on_inconsistent_config() {
    chip.unstableRegister = 0x0F;
    TEST_ASSERT_FALSE(link->probe());
}

// --- startup ---

void test_startup_without_sensor_reports_absent_without_writes() {
    chip.present = false;
    runCycles(3000);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkState::kAbsent), static_cast<int>(link->state()));
    TEST_ASSERT_EQUAL(0, chip.writes.size());
    TEST_ASSERT_EQUAL(0, chip.eepromWriteAttempts);
}

void test_startup_with_sensor_identifies() {
    const int cycles = runUntilOperational();
    TEST_ASSERT_TRUE(cycles > 0);
    constexpr size_t kReads = SensorLink::kEepromReadsPerCycle;
    TEST_ASSERT_TRUE(cycles <= static_cast<int>(1 + (66 + kReads - 1) / kReads));  // probe + reads
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kChipId, link->identity().chipId, kChipIdLength);
    TEST_ASSERT_EQUAL(static_cast<int>(calblock::Status::kValid),
                      static_cast<int>(link->identity().calibration.status));
    TEST_ASSERT_EQUAL(8300, link->identity().calibration.block.sens[0][kAxisX]);
    TEST_ASSERT_FALSE(link->identity().asicEepromInvalid);
    TEST_ASSERT_TRUE(link->takeBecameOperational());
    TEST_ASSERT_FALSE(link->takeBecameOperational());
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

// Each EEPROM read frame takes ~207 us at 800 kHz: more than one per cycle overruns 1 ms.
void test_identification_eeprom_reads_per_cycle_capped() {
    int maxReadsPerCycle = 0;
    while (!link->isOperational()) {
        const int before = chip.eepromReads;
        link->runCycle();
        const int reads = chip.eepromReads - before;
        maxReadsPerCycle = reads > maxReadsPerCycle ? reads : maxReadsPerCycle;
    }
    TEST_ASSERT_EQUAL(66, chip.eepromReads);  // chip ID + calibration block, each byte once
    TEST_ASSERT_EQUAL(static_cast<int>(SensorLink::kEepromReadsPerCycle), maxReadsPerCycle);
}

void test_initial_state_adopted_from_sensor() {
    // EEPROM defaults selecting G150 on all axes: reported as is, nothing written
    const int cycles = runUntilOperational();
    TEST_ASSERT_TRUE(cycles > 0);
    for (size_t axis = 0; axis < kNumAxes; ++axis) {
        TEST_ASSERT_EQUAL(kG150, link->initialChannelState().gain[axis]);
    }
    TEST_ASSERT_EQUAL_HEX8(kAllAxesMask, link->initialChannelState().enableMask);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_absent_calibration_block() {
    loadSensorEeprom(kChipId, "erased");
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    TEST_ASSERT_EQUAL(static_cast<int>(calblock::Status::kAbsent),
                      static_cast<int>(link->identity().calibration.status));
}

void test_asic_eeprom_invalid_still_operated() {
    chip.reg[0x3F] = 0x01;  // EEPROM checksum error
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    TEST_ASSERT_TRUE(link->identity().asicEepromInvalid);
}

void test_identification_waits_while_busy() {
    chip.setBusy(true);
    link->runCycle();  // probe
    runCycles(50);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkState::kIdentifying), static_cast<int>(link->state()));
    chip.setBusy(false);
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
}

void test_identification_busy_timeout() {
    chip.setBusy(true);
    runCycles(1 + SensorLink::kIdentifyTimeoutCycles + 1);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkState::kAbsent), static_cast<int>(link->state()));
}

void test_identification_fails_without_eeprom_ack() {
    chip.eepromAcks = false;
    runCycles(2);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkState::kAbsent), static_cast<int>(link->state()));
}

void test_samples_during_identification_are_reported() {
    link->runCycle();  // probe
    const LinkCycle cycle = link->runCycle();
    TEST_ASSERT_TRUE(cycle.hasSample);
    TEST_ASSERT_FALSE(link->isOperational());
}

// --- loss detection and recovery ---

void test_nine_implausible_samples_keep_operational() {
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    driver.setInjectImplausibleFrames(true);
    for (int i = 0; i < 9; ++i) {
        const LinkCycle cycle = link->runCycle();
        TEST_ASSERT_FALSE(cycle.isPlausible);
    }
    TEST_ASSERT_TRUE(link->isOperational());
    driver.setInjectImplausibleFrames(false);
    TEST_ASSERT_TRUE(link->runCycle().isPlausible);
    driver.setInjectImplausibleFrames(true);
    runCycles(9);
    TEST_ASSERT_TRUE(link->isOperational());  // counter was reset by the plausible sample
}

void test_ten_implausible_samples_lose_sensor() {
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    chip.present = false;
    runCycles(10);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkState::kLost), static_cast<int>(link->state()));
}

void test_reprobe_at_least_once_per_second() {
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    chip.present = false;
    runCycles(10);
    const int burstsBefore = chip.burstReads;
    chip.present = true;
    runCycles(1000);
    TEST_ASSERT_TRUE(chip.burstReads > burstsBefore);
    TEST_ASSERT_TRUE(link->isOperational());
}

void test_lost_stays_lost_while_absent() {
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    chip.present = false;
    runCycles(5000);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkState::kLost), static_cast<int>(link->state()));
    TEST_ASSERT_EQUAL(0, chip.eepromWriteAttempts);
}

void test_different_sensor_reidentified() {
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    link->takeBecameOperational();
    chip.present = false;
    runCycles(10);

    const uint8_t otherId[kChipIdLength] = {1, 2, 3, 4, 5, 6};
    loadSensorEeprom(otherId, "flipped_byte");
    chip.present = true;
    for (int i = 0; i < 2000 && !link->isOperational(); ++i) {
        link->runCycle();
    }
    TEST_ASSERT_TRUE(link->isOperational());
    TEST_ASSERT_TRUE(link->takeBecameOperational());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(otherId, link->identity().chipId, kChipIdLength);
    TEST_ASSERT_EQUAL(static_cast<int>(calblock::Status::kCorrupt),
                      static_cast<int>(link->identity().calibration.status));
}

// --- failure reasons (diagnostics) ---

void test_failure_reason_probe_implausible() {
    chip.present = false;
    link->runCycle();
    TEST_ASSERT_EQUAL(static_cast<int>(LinkFailure::kProbeImplausibleBurst), static_cast<int>(link->lastFailure()));
}

void test_failure_reason_probe_inconsistent() {
    chip.unstableRegister = 0x09;
    link->runCycle();
    TEST_ASSERT_EQUAL(static_cast<int>(LinkFailure::kProbeInconsistentConfig),
                      static_cast<int>(link->lastFailure()));
}

void test_failure_reason_no_eeprom_ack() {
    chip.eepromAckIndex = 30;  // acknowledge later than the 16-byte scan window
    runCycles(2);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkState::kAbsent), static_cast<int>(link->state()));
    TEST_ASSERT_EQUAL(static_cast<int>(LinkFailure::kNoEepromAck), static_cast<int>(link->lastFailure()));
}

void test_failure_reason_implausible_while_identifying() {
    link->runCycle();  // probe ok
    driver.setInjectImplausibleFrames(true);
    link->runCycle();
    TEST_ASSERT_EQUAL(static_cast<int>(LinkFailure::kImplausibleBurst), static_cast<int>(link->lastFailure()));
}

void test_failure_reason_identify_timeout() {
    chip.setBusy(true);
    runCycles(1 + SensorLink::kIdentifyTimeoutCycles + 1);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkFailure::kIdentifyTimeout), static_cast<int>(link->lastFailure()));
}

void test_failure_reason_loss() {
    TEST_ASSERT_TRUE(runUntilOperational() > 0);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkFailure::kNone), static_cast<int>(link->lastFailure()));
    chip.present = false;
    runCycles(10);
    TEST_ASSERT_EQUAL(static_cast<int>(LinkFailure::kImplausibleBurst), static_cast<int>(link->lastFailure()));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_probe_succeeds_without_writes);
    RUN_TEST(test_probe_fails_without_sensor);
    RUN_TEST(test_probe_fails_on_reserved_status_bits);
    RUN_TEST(test_probe_fails_on_inconsistent_config);
    RUN_TEST(test_startup_without_sensor_reports_absent_without_writes);
    RUN_TEST(test_startup_with_sensor_identifies);
    RUN_TEST(test_identification_eeprom_reads_per_cycle_capped);
    RUN_TEST(test_initial_state_adopted_from_sensor);
    RUN_TEST(test_absent_calibration_block);
    RUN_TEST(test_asic_eeprom_invalid_still_operated);
    RUN_TEST(test_identification_waits_while_busy);
    RUN_TEST(test_identification_busy_timeout);
    RUN_TEST(test_identification_fails_without_eeprom_ack);
    RUN_TEST(test_samples_during_identification_are_reported);
    RUN_TEST(test_nine_implausible_samples_keep_operational);
    RUN_TEST(test_ten_implausible_samples_lose_sensor);
    RUN_TEST(test_reprobe_at_least_once_per_second);
    RUN_TEST(test_lost_stays_lost_while_absent);
    RUN_TEST(test_different_sensor_reidentified);
    RUN_TEST(test_failure_reason_probe_implausible);
    RUN_TEST(test_failure_reason_probe_inconsistent);
    RUN_TEST(test_failure_reason_no_eeprom_ack);
    RUN_TEST(test_failure_reason_implausible_while_identifying);
    RUN_TEST(test_failure_reason_identify_timeout);
    RUN_TEST(test_failure_reason_loss);
    return UNITY_END();
}
