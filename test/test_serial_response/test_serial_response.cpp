#include <unity.h>

#include <math.h>
#include <string.h>

#include "response.h"

using namespace serial_proto;

namespace {

char buffer[700];

}  // namespace

void setUp() {}
void tearDown() {}

void test_ok_without_payload() {
    LineWriter writer(buffer, sizeof(buffer));
    startOk(writer);
    TEST_ASSERT_EQUAL_STRING("OK", writer.line());
}

void test_ok_with_key_values() {
    LineWriter writer(buffer, sizeof(buffer));
    const uint8_t gain[] = {0, 3, 2};
    startOk(writer).string("model", "SENM3DX").uintValue("n", 1000).intValue("t", -5).list("gain", gain, 3);
    TEST_ASSERT_EQUAL_STRING("OK model=SENM3DX n=1000 t=-5 gain=0,3,2", writer.line());
}

void test_err_lines() {
    LineWriter writer(buffer, sizeof(buffer));
    startErr(writer, Error::kSensorLost).uintValue("n", 400);
    TEST_ASSERT_EQUAL_STRING("ERR sensor_lost n=400", writer.line());
    LineWriter other(buffer, sizeof(buffer));
    startErr(other, Error::kBusy);
    TEST_ASSERT_EQUAL_STRING("ERR busy", other.line());
}

void test_data_line_starts_with_key() {
    LineWriter writer(buffer, sizeof(buffer));
    writer.uintValue("a", 1).uintValue("b", 2);
    TEST_ASSERT_EQUAL_STRING("a=1 b=2", writer.line());
}

void test_hex_values() {
    LineWriter writer(buffer, sizeof(buffer));
    writer.hex8("status", 0x1D).hex16("addr", 0x100).hex8("key", 0xA5);
    TEST_ASSERT_EQUAL_STRING("status=0x1D addr=0x100 key=0xA5", writer.line());
}

void test_hex_bytes_full_eeprom() {
    uint8_t bytes[256];
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        bytes[i] = static_cast<uint8_t>(i);
    }
    LineWriter writer(buffer, sizeof(buffer));
    startOk(writer).hex16("addr", 0x100).uintValue("len", 256).hexBytes("data", bytes, 256).hex8("sum", 0x80);
    TEST_ASSERT_FALSE(writer.isOverflowed());
    const char* data = strstr(writer.line(), "data=") + 5;
    TEST_ASSERT_EQUAL_STRING_LEN("000102", data, 6);
    TEST_ASSERT_EQUAL(' ', data[512]);
    TEST_ASSERT_EQUAL_STRING_LEN("FEFF", data + 508, 4);
}

void test_numbers_and_nan() {
    LineWriter writer(buffer, sizeof(buffer));
    writer.number("x", 1.23456, 3).number("y", -0.5, 1).number("z", NAN, 3).number("w", INFINITY, 2);
    TEST_ASSERT_EQUAL_STRING("x=1.235 y=-0.5 z=nan w=nan", writer.line());
}

void test_overflow_truncates_and_reports() {
    char small[8];
    LineWriter writer(small, sizeof(small));
    writer.string("key", "toolong");
    TEST_ASSERT_TRUE(writer.isOverflowed());
    TEST_ASSERT_EQUAL_STRING("key=too", writer.line());
}

void test_reserved_starts() {
    TEST_ASSERT_TRUE(isReservedStart("OK"));
    TEST_ASSERT_TRUE(isReservedStart("ok fine"));
    TEST_ASSERT_TRUE(isReservedStart("ERR x"));
    TEST_ASSERT_TRUE(isReservedStart("Errors=3"));
    TEST_ASSERT_TRUE(isReservedStart("# log"));
    TEST_ASSERT_FALSE(isReservedStart("CHECK B3 PASS"));
    TEST_ASSERT_FALSE(isReservedStart(" OK"));
    TEST_ASSERT_FALSE(isReservedStart(""));
}

void test_ecat_state_tokens() {
    TEST_ASSERT_EQUAL_STRING("absent", ecatStateToken(false, 0x08));
    TEST_ASSERT_EQUAL_STRING("init", ecatStateToken(true, 0x81));  // watchdog bit ignored
    TEST_ASSERT_EQUAL_STRING("preop", ecatStateToken(true, 0x02));
    TEST_ASSERT_EQUAL_STRING("safeop", ecatStateToken(true, 0x04));
    TEST_ASSERT_EQUAL_STRING("op", ecatStateToken(true, 0x08));
    TEST_ASSERT_EQUAL_STRING("unknown", ecatStateToken(true, 0x00));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_ok_without_payload);
    RUN_TEST(test_ok_with_key_values);
    RUN_TEST(test_err_lines);
    RUN_TEST(test_data_line_starts_with_key);
    RUN_TEST(test_hex_values);
    RUN_TEST(test_hex_bytes_full_eeprom);
    RUN_TEST(test_numbers_and_nan);
    RUN_TEST(test_overflow_truncates_and_reports);
    RUN_TEST(test_reserved_starts);
    RUN_TEST(test_ecat_state_tokens);
    return UNITY_END();
}
