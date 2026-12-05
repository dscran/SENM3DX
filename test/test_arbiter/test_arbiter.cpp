#include <unity.h>

#include <optional>
#include <vector>

#include "../support/fake_senm3dx.h"
#include "arbiter.h"

using namespace arbiter;
using senm3dx::ChannelState;
using senm3dx::kAxisX;
using senm3dx::kAxisY;
using senm3dx::kAxisZ;

namespace {

fake::Senm3dx chip;
senm3dx::Driver driver(chip);
std::optional<Arbiter> arb;

struct Trace {
    std::vector<bool> valid;
    std::vector<Outcome> outcomes;
};

// One acquisition cycle: burst read, then the arbiter with that burst's STATUS.
CycleResult cycle(bool operational = true) {
    senm3dx::RawSample sample{};
    driver.readBurst(sample);
    return arb->runCycle(operational, sample.status);
}

Trace run(int cycles) {
    Trace trace;
    for (int i = 0; i < cycles; ++i) {
        const CycleResult result = cycle();
        trace.valid.push_back(result.isSampleValid);
        if (result.outcome.isDone) {
            trace.outcomes.push_back(result.outcome);
        }
    }
    return trace;
}

void setChipState(uint8_t gx, uint8_t gy, uint8_t gz, uint8_t logicalEnable) {
    chip.reg[0x0E] = gx;
    chip.reg[0x10] = gy;
    chip.reg[0x0F] = gz;
    chip.reg[0x09] = static_cast<uint8_t>(0x08 | (logicalEnable & 1) | ((logicalEnable & 2) << 1) |
                                          ((logicalEnable & 4) >> 1));
    arb->adoptState(driver.readChannelState());
}

Command plcGain(uint8_t tag, uint8_t axis, uint8_t code) {
    uint8_t gain[3] = {0, 0, 0};
    gain[axis] = code;
    return plcSet(tag, senm3dx::axisBit(axis), gain, 0, 0);
}

}  // namespace

void setUp() {
    chip = fake::Senm3dx();
    chip.busyBurstsAfterGainWrite = 3;
    arb.emplace(driver);
    setChipState(0, 0, 0, senm3dx::kAllAxesMask);
}
void tearDown() {}

// --- 5.1 normalised commands ---

void test_gain_cycle_sequence() {
    ChannelState s{{0, 0, 0}, senm3dx::kAllAxesMask};
    s = nextInGainCycle(s, kAxisY);
    TEST_ASSERT_EQUAL(1, s.gain[kAxisY]);
    s = nextInGainCycle(s, kAxisY);
    TEST_ASSERT_EQUAL(2, s.gain[kAxisY]);
    s = nextInGainCycle(s, kAxisY);
    TEST_ASSERT_EQUAL(3, s.gain[kAxisY]);
    s = nextInGainCycle(s, kAxisY);
    TEST_ASSERT_FALSE(s.isEnabled(kAxisY));
    TEST_ASSERT_TRUE(s.isEnabled(kAxisX));
    s = nextInGainCycle(s, kAxisY);
    TEST_ASSERT_TRUE(s.isEnabled(kAxisY));
    TEST_ASSERT_EQUAL(0, s.gain[kAxisY]);
}

void test_panel_cycle_through_sensor() {
    const uint8_t expectedGain[] = {1, 2, 3, 3, 0};
    const bool expectedEnabled[] = {true, true, true, false, true};
    for (int press = 0; press < 5; ++press) {
        arb->submit(panelCycleGain(kAxisZ));
        const Trace trace = run(20);
        TEST_ASSERT_EQUAL(1, trace.outcomes.size());
        TEST_ASSERT_FALSE(trace.outcomes[0].isError);
        TEST_ASSERT_EQUAL(expectedGain[press], arb->state().gain[kAxisZ]);
        TEST_ASSERT_EQUAL(expectedEnabled[press], arb->state().isEnabled(kAxisZ));
        TEST_ASSERT_EQUAL(expectedEnabled[press], driver.readChannelState().isEnabled(kAxisZ));
    }
    TEST_ASSERT_EQUAL_HEX8(0x08, chip.reg[0x09] & 0x08);  // temperature stays on
}

void test_invalid_gain_code_rejected_whole() {
    uint8_t gain[3] = {5, 2, 0};
    arb->submit(plcSet(7, 0x03, gain, 0x07, 0x00));  // GainX = 5 invalid, GainY valid, disable all
    const Trace trace = run(5);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].isError);
    TEST_ASSERT_EQUAL(7, trace.outcomes[0].tag);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_rejected_when_not_operational() {
    arb->submit(plcGain(3, kAxisX, 2));
    const CycleResult result = cycle(false);
    TEST_ASSERT_TRUE(result.outcome.isDone);
    TEST_ASSERT_TRUE(result.outcome.isError);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_panel_after_plc() {
    arb->submit(plcGain(1, kAxisZ, 2));
    arb->submit(panelCycleGain(kAxisZ));
    const Trace trace = run(30);
    TEST_ASSERT_EQUAL(2, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].source == Source::kPlc);
    TEST_ASSERT_TRUE(trace.outcomes[1].source == Source::kPanel);
    TEST_ASSERT_EQUAL(3, arb->state().gain[kAxisZ]);
}

void test_plc_sets_only_selected_gain() {
    uint8_t gain[3] = {3, 3, 3};
    arb->submit(plcSet(2, senm3dx::axisBit(kAxisY), gain, 0, 0));
    run(20);
    TEST_ASSERT_EQUAL(0, arb->state().gain[kAxisX]);
    TEST_ASSERT_EQUAL(3, arb->state().gain[kAxisY]);
    TEST_ASSERT_EQUAL(0, arb->state().gain[kAxisZ]);
    TEST_ASSERT_EQUAL(1, chip.writes.size());
}

void test_plc_channel_enable_select() {
    uint8_t gain[3] = {0, 0, 0};
    arb->submit(plcSet(2, 0, gain, senm3dx::axisBit(kAxisX), 0x00));  // disable X only
    const Trace trace = run(3);
    TEST_ASSERT_FALSE(trace.outcomes.at(0).isError);
    TEST_ASSERT_EQUAL_HEX8(senm3dx::axisBit(kAxisY) | senm3dx::axisBit(kAxisZ), arb->state().enableMask);
}

void test_unchanged_values_complete_without_writes() {
    arb->submit(plcGain(4, kAxisX, 0));
    const Trace trace = run(2);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_FALSE(trace.outcomes[0].isError);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_queue_full() {
    for (size_t i = 0; i < Arbiter::kQueueCapacity; ++i) {
        TEST_ASSERT_TRUE(arb->submit(panelCycleGain(kAxisX)));
    }
    TEST_ASSERT_FALSE(arb->submit(panelCycleGain(kAxisX)));
}

// --- 5.2 gain switch state machine ---

void test_busy_clears_after_5ms() {
    chip.setBusy(true);
    arb->submit(plcGain(1, kAxisX, 2));
    run(5);  // busy for 5 cycles: nothing written
    TEST_ASSERT_EQUAL(0, chip.writes.size());
    chip.setBusy(false);
    run(1);
    TEST_ASSERT_EQUAL(1, chip.writes.size());
    TEST_ASSERT_EQUAL_HEX8(0x0E, chip.writes[0].first);
}

void test_busy_stuck_is_error_without_write() {
    chip.setBusy(true);
    arb->submit(plcGain(9, kAxisX, 2));
    const Trace trace = run(60);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].isError);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
    for (bool valid : trace.valid) {
        TEST_ASSERT_TRUE(valid);  // nothing written: no invalid window
    }
}

void test_busy_stuck_timing() {
    chip.setBusy(true);
    arb->submit(plcGain(9, kAxisX, 2));
    run(1);  // command started
    const Trace within = run(50);
    TEST_ASSERT_EQUAL(0, within.outcomes.size());
    const Trace after = run(1);
    TEST_ASSERT_EQUAL(1, after.outcomes.size());
}

void test_samples_invalid_exactly_during_window() {
    chip.busyBurstsAfterGainWrite = 5;  // busy on the 4 bursts after the write, clear on the 5th
    arb->submit(plcGain(1, kAxisX, 3));
    const Trace trace = run(10);
    // cycle 0: command starts; cycle 1: busy clear -> write (sample read before the write: valid)
    // cycles 2-5: busy -> invalid; cycle 6: first sample with busy clear -> valid, done
    const bool expected[] = {true, true, false, false, false, false, true, true, true, true};
    for (size_t i = 0; i < 10; ++i) {
        TEST_ASSERT_EQUAL_MESSAGE(expected[i], trace.valid[i], "cycle");
    }
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_FALSE(trace.outcomes[0].isError);
}

void test_busy_never_seen_needs_min_cycles() {
    chip.busyBurstsAfterGainWrite = 0;
    arb->submit(plcGain(1, kAxisX, 3));
    const Trace trace = run(5);
    const bool expected[] = {true, true, false, true, true};
    for (size_t i = 0; i < 5; ++i) {
        TEST_ASSERT_EQUAL_MESSAGE(expected[i], trace.valid[i], "cycle");
    }
}

void test_two_presses_200ms_apart() {
    chip.busyBurstsAfterGainWrite = 5;
    arb->submit(panelCycleGain(kAxisX));
    run(200);
    arb->submit(panelCycleGain(kAxisX));
    run(200);
    TEST_ASSERT_EQUAL(senm3dx::kG150, arb->state().gain[kAxisX]);
}

void test_second_press_during_running_switch() {
    chip.busyBurstsAfterGainWrite = 40;  // switch still running when the second press arrives
    arb->submit(panelCycleGain(kAxisX));
    run(20);
    arb->submit(panelCycleGain(kAxisX));
    const Trace trace = run(200);
    TEST_ASSERT_EQUAL(2, trace.outcomes.size());
    TEST_ASSERT_FALSE(trace.outcomes[0].isError);
    TEST_ASSERT_FALSE(trace.outcomes[1].isError);
    TEST_ASSERT_EQUAL(senm3dx::kG150, arb->state().gain[kAxisX]);
    TEST_ASSERT_EQUAL(senm3dx::kG150, driver.readChannelState().gain[kAxisX]);
}

void test_multi_axis_command_sequential() {
    uint8_t gain[3] = {1, 2, 3};
    arb->submit(plcSet(5, 0x07, gain, 0, 0));
    const Trace trace = run(40);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_FALSE(trace.outcomes[0].isError);
    TEST_ASSERT_EQUAL(1, arb->state().gain[kAxisX]);
    TEST_ASSERT_EQUAL(2, arb->state().gain[kAxisY]);
    TEST_ASSERT_EQUAL(3, arb->state().gain[kAxisZ]);
}

void test_sensor_lost_aborts_command() {
    chip.setBusy(true);
    arb->submit(plcGain(6, kAxisX, 2));
    run(3);
    const CycleResult result = cycle(false);
    TEST_ASSERT_TRUE(result.outcome.isDone);
    TEST_ASSERT_TRUE(result.outcome.isError);
}

// --- 5.3 state mirroring ---

void test_read_back_mismatch_reports_error_and_read_back() {
    chip.ignoreWrites = true;
    arb->submit(plcGain(8, kAxisY, 3));
    const Trace trace = run(10);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].isError);
    TEST_ASSERT_EQUAL(0, arb->state().gain[kAxisY]);  // read-back, not the request
}

void test_enable_read_back_mismatch_is_error() {
    setChipState(3, 0, 0, senm3dx::kAllAxesMask);
    chip.ignoreWrites = true;
    arb->submit(panelCycleGain(kAxisX));  // G15 -> OFF: enable write only
    const Trace trace = run(3);
    TEST_ASSERT_TRUE(trace.outcomes.at(0).isError);
    TEST_ASSERT_TRUE(arb->state().isEnabled(kAxisX));
}

void test_external_change_adopted_within_100ms() {
    run(5);
    chip.reg[0x0F] = 0x01;  // Z gain changed outside the controller (e.g. sensor reset)
    run(100);
    TEST_ASSERT_EQUAL(1, arb->state().gain[kAxisZ]);
}

void test_no_refresh_while_command_runs() {
    chip.busyBurstsAfterGainWrite = 45;
    arb->submit(plcGain(1, kAxisX, 2));
    run(2);  // written
    const size_t writes = chip.writes.size();
    run(40);
    TEST_ASSERT_EQUAL(writes, chip.writes.size());
    TEST_ASSERT_EQUAL(2, arb->state().gain[kAxisX]);
}

// --- 9.9 state a sample was read with ---

void test_write_cycle_reports_state_before_write() {
    arb->submit(plcGain(1, kAxisX, senm3dx::kG15));
    for (int i = 0; i < 5; ++i) {
        const size_t writesBefore = chip.writes.size();
        const CycleResult result = cycle();
        if (chip.writes.size() > writesBefore) {
            TEST_ASSERT_TRUE(result.isSampleValid);
            TEST_ASSERT_EQUAL(senm3dx::kG3000, result.sampleState.gain[kAxisX]);
            TEST_ASSERT_EQUAL(senm3dx::kG15, arb->state().gain[kAxisX]);
            return;
        }
    }
    TEST_FAIL_MESSAGE("no gain write");
}

// OFF -> G3000: the enable write comes in the cycle that finishes the command, after that
// cycle's sample was read with the channel still off.
void test_enable_cycle_reports_axis_still_off() {
    setChipState(3, 0, 0, senm3dx::kAllAxesMask & ~senm3dx::axisBit(kAxisX));
    arb->submit(panelCycleGain(kAxisX));
    for (int i = 0; i < 20; ++i) {
        const CycleResult result = cycle();
        if (result.outcome.isDone) {
            TEST_ASSERT_FALSE(result.sampleState.isEnabled(kAxisX));
            TEST_ASSERT_TRUE(arb->state().isEnabled(kAxisX));
            return;
        }
    }
    TEST_FAIL_MESSAGE("command not done");
}

// --- serial source (serial-interface 2.4) ---

void test_serial_after_plc_last_writer_wins() {
    arb->submit(plcGain(1, kAxisZ, 2));
    arb->submit(serialGain(42, kAxisZ, 1));
    const Trace trace = run(40);
    TEST_ASSERT_EQUAL(2, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[1].source == Source::kSerial);
    TEST_ASSERT_EQUAL(42, trace.outcomes[1].tag);
    TEST_ASSERT_TRUE(trace.outcomes[1].failure == Failure::kNone);
    TEST_ASSERT_EQUAL(1, arb->state().gain[kAxisZ]);
    TEST_ASSERT_EQUAL(1, driver.readChannelState().gain[kAxisZ]);
}

void test_serial_channel_enable() {
    arb->submit(serialChannelEnable(7, 0x05));
    const Trace trace = run(3);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].failure == Failure::kNone);
    TEST_ASSERT_EQUAL_HEX8(0x05, arb->state().enableMask);
    TEST_ASSERT_EQUAL_HEX8(0x08, chip.reg[0x09] & 0x08);  // temperature stays on
}

void test_serial_invalid_gain_code_rejected() {
    arb->submit(serialGain(3, kAxisX, 5));
    const Trace trace = run(3);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].isError);
    TEST_ASSERT_TRUE(trace.outcomes[0].failure == Failure::kInvalid);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_serial_rejected_when_not_operational() {
    arb->submit(serialChannelEnable(4, 0x07));
    const CycleResult result = cycle(false);
    TEST_ASSERT_TRUE(result.outcome.isDone);
    TEST_ASSERT_TRUE(result.outcome.source == Source::kSerial);
    TEST_ASSERT_TRUE(result.outcome.failure == Failure::kNotOperational);
    TEST_ASSERT_EQUAL(0, chip.writes.size());
}

void test_serial_read_back_mismatch_is_failed_with_read_back() {
    chip.ignoreWrites = true;
    arb->submit(serialGain(9, kAxisY, 3));
    const Trace trace = run(10);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].failure == Failure::kFailed);
    TEST_ASSERT_EQUAL(0, arb->state().gain[kAxisY]);
}

void test_busy_stuck_failure_reason() {
    chip.setBusy(true);
    arb->submit(serialGain(2, kAxisX, 1));
    const Trace trace = run(60);
    TEST_ASSERT_EQUAL(1, trace.outcomes.size());
    TEST_ASSERT_TRUE(trace.outcomes[0].failure == Failure::kFailed);
}

// B6 relies on this: one counted command write per write frame the chip sees.
void test_command_writes_match_chip_writes() {
    arb->submit(plcGain(1, kAxisX, 3));
    arb->submit(serialGain(2, kAxisY, 1));
    arb->submit(serialChannelEnable(3, 0x05));
    arb->submit(panelCycleGain(kAxisZ));
    uint8_t invalid[3] = {7, 0, 0};
    arb->submit(plcSet(4, 0x01, invalid, 0, 0));  // rejected: no write
    run(80);
    TEST_ASSERT_EQUAL(4, chip.writes.size());
    TEST_ASSERT_EQUAL(chip.writes.size(), arb->commandWrites());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_gain_cycle_sequence);
    RUN_TEST(test_panel_cycle_through_sensor);
    RUN_TEST(test_invalid_gain_code_rejected_whole);
    RUN_TEST(test_rejected_when_not_operational);
    RUN_TEST(test_panel_after_plc);
    RUN_TEST(test_plc_sets_only_selected_gain);
    RUN_TEST(test_plc_channel_enable_select);
    RUN_TEST(test_unchanged_values_complete_without_writes);
    RUN_TEST(test_queue_full);
    RUN_TEST(test_busy_clears_after_5ms);
    RUN_TEST(test_busy_stuck_is_error_without_write);
    RUN_TEST(test_busy_stuck_timing);
    RUN_TEST(test_samples_invalid_exactly_during_window);
    RUN_TEST(test_busy_never_seen_needs_min_cycles);
    RUN_TEST(test_two_presses_200ms_apart);
    RUN_TEST(test_second_press_during_running_switch);
    RUN_TEST(test_multi_axis_command_sequential);
    RUN_TEST(test_sensor_lost_aborts_command);
    RUN_TEST(test_read_back_mismatch_reports_error_and_read_back);
    RUN_TEST(test_enable_read_back_mismatch_is_error);
    RUN_TEST(test_external_change_adopted_within_100ms);
    RUN_TEST(test_no_refresh_while_command_runs);
    RUN_TEST(test_write_cycle_reports_state_before_write);
    RUN_TEST(test_enable_cycle_reports_axis_still_off);
    RUN_TEST(test_serial_after_plc_last_writer_wins);
    RUN_TEST(test_serial_channel_enable);
    RUN_TEST(test_serial_invalid_gain_code_rejected);
    RUN_TEST(test_serial_rejected_when_not_operational);
    RUN_TEST(test_serial_read_back_mismatch_is_failed_with_read_back);
    RUN_TEST(test_busy_stuck_failure_reason);
    RUN_TEST(test_command_writes_match_chip_writes);
    return UNITY_END();
}
