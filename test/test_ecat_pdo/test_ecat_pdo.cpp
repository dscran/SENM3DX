#include <unity.h>

#include <math.h>
#include <string.h>

#include <optional>

#include "../support/fake_senm3dx.h"
#include "ecat_pdo.h"

using namespace ecat_pdo;
using senm3dx::kAxisX;
using senm3dx::kAxisY;
using senm3dx::kAxisZ;

namespace {

float floatAt(const uint8_t* image, size_t offset) {
    float value;
    memcpy(&value, image + offset, sizeof(value));
    return value;
}

uint16_t u16At(const uint8_t* image, size_t offset) {
    return static_cast<uint16_t>(image[offset] | (image[offset + 1] << 8));
}

// Sensor, arbiter and handshake wired like the acquisition cycle (burst, PLC command,
// arbiter, input image packed with the state the sample was read with, then the outcome);
// the sensor is operational unless `operational` is false.
struct Device {
    fake::Senm3dx chip;
    senm3dx::Driver driver{chip};
    arbiter::Arbiter arb{driver};
    Handshake handshake;
    uint8_t outputImage[kOutputSize] = {};
    uint8_t inputImage[kInputSize] = {};
    bool isOutputValid = true;
    bool operational = true;
    calblock::Status calStatus = calblock::Status::kAbsent;
    uint16_t counter = 0;

    Device() {
        chip.busyBurstsAfterGainWrite = 3;
        arb.adoptState(driver.readChannelState());
    }

    void cycle() {
        senm3dx::RawSample raw{};
        const bool plausible = driver.readBurst(raw) && operational;
        arbiter::Command command{};
        if (handshake.poll(isOutputValid, unpackOutputs(outputImage), command)) {
            arb.submit(command);
        }
        const arbiter::CycleResult result = arb.runCycle(operational, raw.status);
        const bool valid = plausible && result.isSampleValid;
        const conversion::Coefficients coefficients = conversion::coefficientsFrom({calStatus, {}});
        InputData data{};
        data.measurement = conversion::convert(coefficients, raw, result.sampleState, valid);
        data.raw = raw;
        data.sampleCounter = counter++;
        data.state = result.sampleState;
        data.isDataValid = valid;
        data.isSensorOperational = operational;
        data.calStatus = calStatus;
        data.isCmdError = handshake.isCmdError();
        data.cmdAck = handshake.cmdAck();
        packInputs(data, inputImage);
        if (result.outcome.isDone && result.outcome.source == arbiter::Source::kPlc) {
            handshake.onOutcome(result.outcome.tag, result.outcome.isError);
        }
    }

    void run(int cycles) {
        for (int i = 0; i < cycles; ++i) {
            cycle();
        }
    }

    void plcCommand(uint8_t gx, uint8_t gy, uint8_t gz, uint8_t enable, uint8_t mask) {
        outputImage[kOffOutGainX] = gx;
        outputImage[kOffOutGainY] = gy;
        outputImage[kOffOutGainZ] = gz;
        outputImage[kOffOutChannelEnable] = enable;
        outputImage[kOffOutCmdMask] = mask;
        ++outputImage[kOffOutCmdCounter];
    }

    uint8_t in(size_t offset) const { return inputImage[offset]; }
    uint8_t flags() const { return inputImage[kOffDeviceFlags]; }
};

std::optional<Device> dev;

}  // namespace

void setUp() {
    dev.emplace();
    dev->run(2);  // enter OP, baseline
}
void tearDown() {}

// --- layout ---

void test_image_sizes() {
    TEST_ASSERT_EQUAL(33, kInputSize);
    TEST_ASSERT_EQUAL(6, kOutputSize);
}

void test_packed_layout() {
    InputData data{};
    data.measurement = {{1.5f, -2.25f, 3.0f}, 23.5f, 0};
    data.raw = {0x21, {0x1111, 0x2222, 0x3333}, 0x4444};
    data.sampleCounter = 0xBEEF;
    data.state = {{1, 2, 3}, 0x05};
    data.isDataValid = true;
    data.isSensorOperational = true;
    data.calStatus = calblock::Status::kValid;
    data.cmdAck = 0x5A;
    uint8_t image[kInputSize];
    packInputs(data, image);
    TEST_ASSERT_EQUAL_FLOAT(1.5f, floatAt(image, 0));
    TEST_ASSERT_TRUE(isnan(floatAt(image, 4)));  // Y disabled
    TEST_ASSERT_EQUAL_FLOAT(3.0f, floatAt(image, 8));
    TEST_ASSERT_EQUAL_FLOAT(23.5f, floatAt(image, 12));
    TEST_ASSERT_EQUAL_HEX16(0xBEEF, u16At(image, 16));
    TEST_ASSERT_EQUAL_HEX16(0x1111, u16At(image, 18));
    TEST_ASSERT_EQUAL_HEX16(0x2222, u16At(image, 20));
    TEST_ASSERT_EQUAL_HEX16(0x3333, u16At(image, 22));
    TEST_ASSERT_EQUAL_HEX16(0x4444, u16At(image, 24));
    TEST_ASSERT_EQUAL(1, image[26]);
    TEST_ASSERT_EQUAL(2, image[27]);
    TEST_ASSERT_EQUAL(3, image[28]);
    TEST_ASSERT_EQUAL_HEX8(0x05, image[29]);
    TEST_ASSERT_EQUAL_HEX8(0x21, image[30]);
    TEST_ASSERT_EQUAL_HEX8(kFlagDataValid | kFlagSensorOperational | kFlagCalValid, image[31]);
    TEST_ASSERT_EQUAL_HEX8(0x5A, image[32]);
}

void test_flags_bits() {
    InputData data{};
    data.calStatus = calblock::Status::kCorrupt;
    data.isAsicEepromInvalid = true;
    data.isCmdError = true;
    data.isDataValid = true;
    data.measurement.overrangeMask = 0x04;
    TEST_ASSERT_EQUAL_HEX8(kFlagDataValid | kFlagCalCorrupt | kFlagAsicEepromInvalid | kFlagOverrange | kFlagCmdError,
                           deviceFlags(data));
    TEST_ASSERT_EQUAL_HEX8(0x01, kFlagDataValid);
    TEST_ASSERT_EQUAL_HEX8(0x40, kFlagCmdError);
}

// --- handshake scenarios ---

void test_set_gain_on_one_axis() {
    dev->plcCommand(0, 3, 0, 0, 0x02);
    dev->run(20);
    TEST_ASSERT_EQUAL(3, dev->in(kOffGainY));
    TEST_ASSERT_EQUAL(2, dev->in(kOffGainX));  // fake sensor powers up at G150: unchanged
    TEST_ASSERT_EQUAL(2, dev->in(kOffGainZ));
    TEST_ASSERT_EQUAL(1, dev->chip.writes.size());
    TEST_ASSERT_EQUAL(dev->outputImage[kOffOutCmdCounter], dev->in(kOffCmdAck));
    TEST_ASSERT_EQUAL(0, dev->flags() & kFlagCmdError);
}

void test_unchanged_counter_keeps_panel_setting() {
    dev->plcCommand(0, 0, 0, 0, 0x01);  // PLC: GainX = 0
    dev->run(20);
    dev->arb.submit(arbiter::panelCycleGain(kAxisX));  // panel: X -> 1
    dev->run(100);  // PLC keeps sending the same outputs
    TEST_ASSERT_EQUAL(1, dev->in(kOffGainX));
}

void test_plc_restart_counter_17() {
    Device& d = *dev;
    d.isOutputValid = false;
    d.run(5);
    d.outputImage[kOffOutGainX] = 3;
    d.outputImage[kOffOutCmdMask] = 0x01;
    d.outputImage[kOffOutCmdCounter] = 17;
    d.isOutputValid = true;
    d.run(20);
    TEST_ASSERT_EQUAL(17, d.in(kOffCmdAck));
    TEST_ASSERT_EQUAL(2, d.in(kOffGainX));
    TEST_ASSERT_EQUAL(0, d.chip.writes.size());
}

void test_outputs_ignored_outside_op() {
    dev->isOutputValid = false;
    dev->plcCommand(3, 3, 3, 0, 0x07);
    dev->run(20);
    TEST_ASSERT_EQUAL(0, dev->chip.writes.size());
    TEST_ASSERT_EQUAL(2, dev->in(kOffGainX));
}

void test_invalid_gain_code_5() {
    dev->plcCommand(5, 0, 0, 0, 0x01);
    dev->run(5);
    TEST_ASSERT_EQUAL(0, dev->chip.writes.size());
    TEST_ASSERT_EQUAL(kFlagCmdError, dev->flags() & kFlagCmdError);
    TEST_ASSERT_EQUAL(dev->outputImage[kOffOutCmdCounter], dev->in(kOffCmdAck));
}

void test_next_good_command_clears_error() {
    dev->plcCommand(5, 0, 0, 0, 0x01);
    dev->run(5);
    dev->plcCommand(1, 0, 0, 0, 0x01);
    dev->run(20);
    TEST_ASSERT_EQUAL(1, dev->in(kOffGainX));
    TEST_ASSERT_EQUAL(0, dev->flags() & kFlagCmdError);
    TEST_ASSERT_EQUAL(dev->outputImage[kOffOutCmdCounter], dev->in(kOffCmdAck));
}

void test_panel_after_plc() {
    dev->plcCommand(0, 0, 2, 0, 0x04);
    dev->run(20);
    dev->arb.submit(arbiter::panelCycleGain(kAxisZ));
    dev->run(20);
    TEST_ASSERT_EQUAL(3, dev->in(kOffGainZ));
}

void test_channel_enable_via_mask() {
    dev->plcCommand(0, 0, 0, 0x00, 0x10);  // bit4: apply ChannelEnable Y (= 0)
    dev->run(5);
    TEST_ASSERT_EQUAL_HEX8(0x05, dev->in(kOffChannelEnable));
    TEST_ASSERT_TRUE(isnan(floatAt(dev->inputImage, kOffFieldY)));
    TEST_ASSERT_FALSE(isnan(floatAt(dev->inputImage, kOffFieldX)));
}

void test_ack_only_after_outcome() {
    dev->chip.busyBurstsAfterGainWrite = 10;
    const uint8_t before = dev->in(kOffCmdAck);
    dev->plcCommand(3, 0, 0, 0, 0x01);
    dev->run(5);  // switch in progress
    TEST_ASSERT_EQUAL(before, dev->in(kOffCmdAck));
    dev->run(20);
    TEST_ASSERT_EQUAL(dev->outputImage[kOffOutCmdCounter], dev->in(kOffCmdAck));
}

void test_reentering_op_during_command_does_not_reapply() {
    dev->chip.busyBurstsAfterGainWrite = 10;
    dev->plcCommand(3, 0, 0, 0, 0x01);  // counter 1
    dev->run(3);
    dev->isOutputValid = false;
    dev->run(1);
    dev->outputImage[kOffOutGainX] = 0;  // PLC restarted with counter 9
    dev->outputImage[kOffOutCmdCounter] = 9;
    dev->isOutputValid = true;
    dev->run(40);
    TEST_ASSERT_EQUAL(9, dev->in(kOffCmdAck));
    TEST_ASSERT_EQUAL(3, dev->in(kOffGainX));  // first command finished, nothing re-applied
}

void test_sample_counter_runs_during_gain_gap() {
    dev->chip.busyBurstsAfterGainWrite = 6;
    dev->plcCommand(3, 0, 0, 0, 0x01);
    uint16_t last = u16At(dev->inputImage, kOffSampleCounter);
    int invalid = 0;
    for (int i = 0; i < 20; ++i) {
        dev->cycle();
        const uint16_t now = u16At(dev->inputImage, kOffSampleCounter);
        TEST_ASSERT_EQUAL(static_cast<uint16_t>(last + 1), now);
        last = now;
        if ((dev->flags() & kFlagDataValid) == 0) {
            ++invalid;
            TEST_ASSERT_TRUE(isnan(floatAt(dev->inputImage, kOffFieldX)));
            TEST_ASSERT_TRUE(isnan(floatAt(dev->inputImage, kOffTemperature)));
        }
    }
    TEST_ASSERT_EQUAL(5, invalid);
}

// --- flags scenarios ---

void test_sensor_lost_flags() {
    dev->operational = false;
    dev->run(1);
    TEST_ASSERT_EQUAL(0, dev->flags() & (kFlagSensorOperational | kFlagDataValid));
    TEST_ASSERT_TRUE(isnan(floatAt(dev->inputImage, kOffFieldX)));
    TEST_ASSERT_TRUE(isnan(floatAt(dev->inputImage, kOffFieldY)));
    TEST_ASSERT_TRUE(isnan(floatAt(dev->inputImage, kOffFieldZ)));
}

void test_sensor_without_calibration_flags() {
    dev->calStatus = calblock::Status::kAbsent;
    dev->run(1);
    TEST_ASSERT_EQUAL(kFlagSensorOperational, dev->flags() & kFlagSensorOperational);
    TEST_ASSERT_EQUAL(0, dev->flags() & (kFlagCalValid | kFlagCalCorrupt));
    TEST_ASSERT_EQUAL(0, dev->flags() & 0x80);
}

// --- 9.9 sample published with the state it was read with ---

// The cycle that writes G15 still reads its sample at G3000: 1 mT, not 1000 counts / 6.
void test_write_cycle_sample_keeps_old_gain() {
    dev->chip.reg[0x0E] = senm3dx::kG3000;
    dev->arb.adoptState(dev->driver.readChannelState());
    dev->chip.setAdc(32768 + 1000, 32768, 32768, 23777);
    dev->plcCommand(senm3dx::kG15, 0, 0, 0, 0x01);
    bool isWriteSeen = false;
    for (int i = 0; i < 30; ++i) {
        const size_t writesBefore = dev->chip.writes.size();
        dev->cycle();
        if (dev->chip.writes.size() > writesBefore) {
            isWriteSeen = true;
            TEST_ASSERT_TRUE(dev->flags() & kFlagDataValid);
            TEST_ASSERT_EQUAL(senm3dx::kG3000, dev->in(kOffGainX));
            TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0f, floatAt(dev->inputImage, kOffFieldX));
        }
    }
    TEST_ASSERT_TRUE(isWriteSeen);
    TEST_ASSERT_EQUAL(senm3dx::kG15, dev->in(kOffGainX));
}

// Following docs/twincat-integration.md, the PLC reads the state once CmdAck = CmdCounter;
// it must already show the change (the enable write and the outcome share one cycle).
void test_ack_arrives_with_new_channel_enable() {
    dev->plcCommand(0, 0, 0, 0x05, 0x10);  // disable Y only
    const uint8_t counter = dev->outputImage[kOffOutCmdCounter];
    for (int i = 0; i < 10 && dev->in(kOffCmdAck) != counter; ++i) {
        dev->cycle();
    }
    TEST_ASSERT_EQUAL(counter, dev->in(kOffCmdAck));
    TEST_ASSERT_EQUAL_HEX8(0x05, dev->in(kOffChannelEnable));
    TEST_ASSERT_TRUE(isnan(floatAt(dev->inputImage, kOffFieldY)));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_image_sizes);
    RUN_TEST(test_packed_layout);
    RUN_TEST(test_flags_bits);
    RUN_TEST(test_set_gain_on_one_axis);
    RUN_TEST(test_unchanged_counter_keeps_panel_setting);
    RUN_TEST(test_plc_restart_counter_17);
    RUN_TEST(test_outputs_ignored_outside_op);
    RUN_TEST(test_invalid_gain_code_5);
    RUN_TEST(test_next_good_command_clears_error);
    RUN_TEST(test_panel_after_plc);
    RUN_TEST(test_channel_enable_via_mask);
    RUN_TEST(test_ack_only_after_outcome);
    RUN_TEST(test_reentering_op_during_command_does_not_reapply);
    RUN_TEST(test_sample_counter_runs_during_gain_gap);
    RUN_TEST(test_sensor_lost_flags);
    RUN_TEST(test_sensor_without_calibration_flags);
    RUN_TEST(test_write_cycle_sample_keeps_old_gain);
    RUN_TEST(test_ack_arrives_with_new_channel_enable);
    return UNITY_END();
}
