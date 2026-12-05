#include <unity.h>

#include <math.h>
#include <string.h>

#include "format.h"

void setUp() {}
void tearDown() {}

void test_field_decimals_per_gain() {
    char text[16];
    ui::formatField(text, sizeof(text), 1.23456f, 0);
    TEST_ASSERT_EQUAL_STRING("+1.235", text);
    ui::formatField(text, sizeof(text), -12.345f, 1);
    TEST_ASSERT_EQUAL_STRING("-12.35", text);  // binary float: -12.3450003
    ui::formatField(text, sizeof(text), 123.456f, 2);
    TEST_ASSERT_EQUAL_STRING("+123.46", text);
    ui::formatField(text, sizeof(text), 1234.56f, 3);
    TEST_ASSERT_EQUAL_STRING("+1234.6", text);
}

void test_field_nan_is_dashes() {
    char text[16];
    ui::formatField(text, sizeof(text), NAN, 0);
    TEST_ASSERT_EQUAL_STRING("-------", text);
}

void test_gain_labels() {
    TEST_ASSERT_EQUAL_STRING("G3000", ui::gainLabel(0));
    TEST_ASSERT_EQUAL_STRING("G1500", ui::gainLabel(1));
    TEST_ASSERT_EQUAL_STRING("G150", ui::gainLabel(2));
    TEST_ASSERT_EQUAL_STRING("G15", ui::gainLabel(3));
}

void test_axis_line_gain15() {
    char text[32];
    ui::formatAxisLine(text, sizeof(text), {false, 'Z', true, 1234.56f, 3, false});
    TEST_ASSERT_NOT_NULL(strstr(text, "+1234.6"));
    TEST_ASSERT_NOT_NULL(strstr(text, "G15"));
    TEST_ASSERT_TRUE(strlen(text) <= 21);
}

void test_axis_line_markers() {
    char text[32];
    ui::formatAxisLine(text, sizeof(text), {true, 'Y', true, 1.0f, 0, true});
    TEST_ASSERT_EQUAL('>', text[0]);
    TEST_ASSERT_EQUAL('Y', text[1]);
    TEST_ASSERT_EQUAL('!', text[strlen(text) - 1]);
    TEST_ASSERT_TRUE(strlen(text) <= 21);
    ui::formatAxisLine(text, sizeof(text), {false, 'Y', true, 1.0f, 0, false});
    TEST_ASSERT_EQUAL(' ', text[0]);
    TEST_ASSERT_NULL(strchr(text, '!'));
}

void test_axis_line_invalid_and_off() {
    char text[32];
    ui::formatAxisLine(text, sizeof(text), {false, 'X', true, NAN, 2, false});
    TEST_ASSERT_NOT_NULL(strstr(text, "-------"));
    ui::formatAxisLine(text, sizeof(text), {true, 'X', false, NAN, 2, false});
    TEST_ASSERT_NOT_NULL(strstr(text, "off"));
    TEST_ASSERT_NULL(strstr(text, "G150"));
}

void test_date() {
    char text[16];
    ui::formatDate(text, sizeof(text), 0);
    TEST_ASSERT_EQUAL_STRING("1970-01-01", text);
    ui::formatDate(text, sizeof(text), 20769);
    TEST_ASSERT_EQUAL_STRING("2026-11-12", text);
    ui::formatDate(text, sizeof(text), 11016);
    TEST_ASSERT_EQUAL_STRING("2000-02-29", text);
    ui::formatDate(text, sizeof(text), 65535);
    TEST_ASSERT_EQUAL_STRING("2149-06-06", text);
}

void test_status_labels() {
    TEST_ASSERT_EQUAL_STRING("valid", ui::calStatusLabel(calblock::Status::kValid));
    TEST_ASSERT_EQUAL_STRING("absent", ui::calStatusLabel(calblock::Status::kAbsent));
    TEST_ASSERT_EQUAL_STRING("corrupt", ui::calStatusLabel(calblock::Status::kCorrupt));
    TEST_ASSERT_EQUAL_STRING("OP", ui::ecatStateLabel(true, 0x08));
    TEST_ASSERT_EQUAL_STRING("OP", ui::ecatStateLabel(true, 0x88));
    TEST_ASSERT_EQUAL_STRING("SAFEOP", ui::ecatStateLabel(true, 0x04));
    TEST_ASSERT_EQUAL_STRING("not conn.", ui::ecatStateLabel(true, 0x01));
    TEST_ASSERT_EQUAL_STRING("no EasyCAT", ui::ecatStateLabel(false, 0x08));
}

void test_link_failure_labels() {
    TEST_ASSERT_EQUAL_STRING("no EEPROM acknowledge", ui::linkFailureLabel(senm3dx::LinkFailure::kNoEepromAck));
    TEST_ASSERT_EQUAL_STRING("-", ui::linkFailureLabel(senm3dx::LinkFailure::kNone));
}

void test_chip_id() {
    char text[16];
    const uint8_t id[6] = {0x00, 0x1A, 0xFF, 0x42, 0x07, 0x99};
    ui::formatChipId(text, sizeof(text), id, 6);
    TEST_ASSERT_EQUAL_STRING("001AFF420799", text);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_field_decimals_per_gain);
    RUN_TEST(test_field_nan_is_dashes);
    RUN_TEST(test_gain_labels);
    RUN_TEST(test_axis_line_gain15);
    RUN_TEST(test_axis_line_markers);
    RUN_TEST(test_axis_line_invalid_and_off);
    RUN_TEST(test_date);
    RUN_TEST(test_status_labels);
    RUN_TEST(test_link_failure_labels);
    RUN_TEST(test_chip_id);
    return UNITY_END();
}
