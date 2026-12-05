#include <unity.h>

#include <string>

#include "request.h"

using namespace serial_proto;

namespace {

ParseResult parseDebug(const char* line) {
    return parse(line, true);
}

ParseResult parseRelease(const char* line) {
    return parse(line, false);
}

void assertError(Error expected, const char* line) {
    TEST_ASSERT_EQUAL_STRING_MESSAGE(errorCode(expected), errorCode(parseDebug(line).error), line);
}

void assertKind(Kind expected, const char* line) {
    const ParseResult result = parseDebug(line);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("none", errorCode(result.error), line);
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(expected), static_cast<int>(result.request.kind), line);
}

// Feeds `text` and returns the events in order, with the line text for kLine.
std::string feedAll(LineAssembler& assembler, const std::string& text) {
    std::string events;
    for (char c : text) {
        switch (assembler.feed(c)) {
            case LineAssembler::Event::kLine: events += "[" + std::string(assembler.line()) + "]"; break;
            case LineAssembler::Event::kTooLong: events += "<too long>"; break;
            case LineAssembler::Event::kNone: break;
        }
    }
    return events;
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- framing ---

void test_lf_terminates_and_cr_is_ignored() {
    LineAssembler assembler;
    TEST_ASSERT_EQUAL_STRING("[stat?][*IDN?]", feedAll(assembler, "stat?\r\n*IDN?\n").c_str());
}

void test_lower_case_with_crlf_same_as_upper_case() {
    LineAssembler assembler;
    feedAll(assembler, "stat?\r\n");
    assertKind(Kind::kStat, assembler.line());
}

void test_line_of_255_characters_is_accepted() {
    LineAssembler assembler;
    const std::string line(255, 'A');
    TEST_ASSERT_EQUAL_STRING(("[" + line + "]").c_str(), feedAll(assembler, line + "\n").c_str());
}

void test_overlong_line_then_next_line_normal() {
    LineAssembler assembler;
    const std::string events = feedAll(assembler, std::string(300, 'A') + "\n*IDN?\n");
    TEST_ASSERT_EQUAL_STRING("<too long>[*IDN?]", events.c_str());
}

void test_256_characters_is_too_long() {
    LineAssembler assembler;
    TEST_ASSERT_EQUAL_STRING("<too long>", feedAll(assembler, std::string(256, 'A') + "\n").c_str());
}

void test_empty_line() {
    assertKind(Kind::kEmpty, "");
    assertKind(Kind::kEmpty, "   ");
}

void test_extra_spaces_between_arguments() {
    const ParseResult result = parseDebug("  GAIN   y\t3 ");
    TEST_ASSERT_EQUAL(static_cast<int>(Kind::kGain), static_cast<int>(result.request.kind));
    TEST_ASSERT_EQUAL(1, result.request.axis);
    TEST_ASSERT_EQUAL(3, result.request.value);
}

// --- keywords ---

void test_all_release_keywords() {
    assertKind(Kind::kIdn, "*idn?");
    assertKind(Kind::kHelp, "Help?");
    assertKind(Kind::kStat, "STAT?");
    assertKind(Kind::kMeas, "meas? 100");
    assertKind(Kind::kGain, "GAIN X 0");
    assertKind(Kind::kChen, "chen 7");
    assertKind(Kind::kEeprom, "EEPROM? 0x100 256");
    assertKind(Kind::kCal, "cal?");
    assertKind(Kind::kAbort, "abort");
}

void test_unknown_command() {
    assertError(Error::kUnknownCommand, "FOO");
    assertError(Error::kUnknownCommand, "STAT");  // query without '?'
    assertError(Error::kUnknownCommand, "DBG:NOPE");
}

void test_no_argument_commands_reject_arguments() {
    assertError(Error::kInvalidArgument, "*IDN? 1");
    assertError(Error::kInvalidArgument, "ABORT now");
}

// --- numbers and ranges ---

void test_meas_decimal_and_hex() {
    TEST_ASSERT_EQUAL(1000, parseDebug("MEAS? 1000").request.count);
    TEST_ASSERT_EQUAL(0x10, parseDebug("MEAS? 0x10").request.count);
    TEST_ASSERT_EQUAL(0x10, parseDebug("MEAS? 0X10").request.count);
}

void test_meas_range() {
    TEST_ASSERT_EQUAL(1, parseDebug("MEAS? 1").request.count);
    TEST_ASSERT_EQUAL(10000, parseDebug("MEAS? 10000").request.count);
    assertError(Error::kInvalidArgument, "MEAS? 0");
    assertError(Error::kInvalidArgument, "MEAS? 10001");
}

void test_meas_invalid_numbers() {
    assertError(Error::kInvalidArgument, "MEAS? abc");
    assertError(Error::kInvalidArgument, "MEAS?");
    assertError(Error::kInvalidArgument, "MEAS? -5");
    assertError(Error::kInvalidArgument, "MEAS? 0x");
    assertError(Error::kInvalidArgument, "MEAS? 99999999999");
    assertError(Error::kInvalidArgument, "MEAS? 10 20");
}

void test_gain_arguments() {
    assertError(Error::kInvalidArgument, "GAIN X 5");
    assertError(Error::kInvalidArgument, "GAIN W 1");
    assertError(Error::kInvalidArgument, "GAIN X");
    assertError(Error::kInvalidArgument, "GAIN 1 X");
    const ParseResult result = parseDebug("gain z 0x2");
    TEST_ASSERT_EQUAL(2, result.request.axis);
    TEST_ASSERT_EQUAL(2, result.request.value);
}

void test_chen_range() {
    TEST_ASSERT_EQUAL(0, parseDebug("CHEN 0").request.value);
    TEST_ASSERT_EQUAL(7, parseDebug("CHEN 0x7").request.value);
    assertError(Error::kInvalidArgument, "CHEN 8");
}

void test_eeprom_range_inside_eeprom() {
    const ParseResult full = parseDebug("EEPROM? 0x100 256");
    TEST_ASSERT_EQUAL_HEX16(0x100, full.request.address);
    TEST_ASSERT_EQUAL(256, full.request.length);
    const ParseResult last = parseDebug("EEPROM? 511 1");
    TEST_ASSERT_EQUAL_HEX16(0x1FF, last.request.address);
    assertError(Error::kInvalidArgument, "EEPROM? 0x1F0 32");
    assertError(Error::kInvalidArgument, "EEPROM? 0xFF 1");
    assertError(Error::kInvalidArgument, "EEPROM? 0x200 1");
    assertError(Error::kInvalidArgument, "EEPROM? 0x100 0");
    assertError(Error::kInvalidArgument, "EEPROM? 0x100 257");
}

// --- debug verbs ---

void test_debug_verbs() {
    assertKind(Kind::kDbgInfo, "dbg:info");
    assertKind(Kind::kDbgStats, "DBG:STATS");
    assertKind(Kind::kDbgRaw, "DBG:RAW");
    assertKind(Kind::kDbgButtons, "DBG:BUTTONS");
    assertKind(Kind::kDbgEeprom, "DBG:EEPROM");
    assertKind(Kind::kDbgFaultHang, "DBG:FAULT HANG");
    TEST_ASSERT_TRUE(parseDebug("DBG:FAULT FRAMES ON").request.isOn);
    TEST_ASSERT_FALSE(parseDebug("dbg:fault frames off").request.isOn);
    assertError(Error::kInvalidArgument, "DBG:FAULT FRAMES");
    assertError(Error::kInvalidArgument, "DBG:FAULT FRAMES MAYBE");
    assertError(Error::kInvalidArgument, "DBG:FAULT");
}

void test_debug_check_and_suite() {
    const ParseResult check = parseDebug("DBG:CHECK a7 tight");
    TEST_ASSERT_EQUAL(static_cast<int>(Kind::kDbgCheck), static_cast<int>(check.request.kind));
    TEST_ASSERT_EQUAL(static_cast<int>(CheckId::kA7), static_cast<int>(check.request.check));
    TEST_ASSERT_TRUE(check.request.isTight);
    TEST_ASSERT_FALSE(parseDebug("DBG:CHECK B3").request.isTight);
    assertError(Error::kInvalidArgument, "DBG:CHECK");
    assertError(Error::kInvalidArgument, "DBG:CHECK A3");
    assertError(Error::kInvalidArgument, "DBG:CHECK B3 LOOSE");
    assertError(Error::kInvalidArgument, "DBG:CHECK B3 TIGHT more");
    TEST_ASSERT_TRUE(parseDebug("DBG:SUITE TIGHT").request.isTight);
    assertKind(Kind::kDbgSuite, "DBG:SUITE");
}

void test_release_parser_rejects_debug_verbs() {
    TEST_ASSERT_EQUAL_STRING("unknown_command", errorCode(parseRelease("DBG:STATS").error));
    TEST_ASSERT_EQUAL_STRING("unknown_command", errorCode(parseRelease("dbg:suite").error));
    TEST_ASSERT_EQUAL_STRING("none", errorCode(parseRelease("STAT?").error));
}

void test_is_abort() {
    TEST_ASSERT_TRUE(isAbort("abort"));
    TEST_ASSERT_TRUE(isAbort(" ABORT "));
    TEST_ASSERT_FALSE(isAbort("STAT?"));
    TEST_ASSERT_FALSE(isAbort("ABORT 1"));
}

void test_every_error_code_text() {
    TEST_ASSERT_EQUAL_STRING("unknown_command", errorCode(Error::kUnknownCommand));
    TEST_ASSERT_EQUAL_STRING("invalid_argument", errorCode(Error::kInvalidArgument));
    TEST_ASSERT_EQUAL_STRING("line_too_long", errorCode(Error::kLineTooLong));
    TEST_ASSERT_EQUAL_STRING("busy", errorCode(Error::kBusy));
    TEST_ASSERT_EQUAL_STRING("aborted", errorCode(Error::kAborted));
    TEST_ASSERT_EQUAL_STRING("not_operational", errorCode(Error::kNotOperational));
    TEST_ASSERT_EQUAL_STRING("sensor_lost", errorCode(Error::kSensorLost));
    TEST_ASSERT_EQUAL_STRING("state_changed", errorCode(Error::kStateChanged));
    TEST_ASSERT_EQUAL_STRING("command_failed", errorCode(Error::kCommandFailed));
    TEST_ASSERT_EQUAL_STRING("queue_full", errorCode(Error::kQueueFull));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_lf_terminates_and_cr_is_ignored);
    RUN_TEST(test_lower_case_with_crlf_same_as_upper_case);
    RUN_TEST(test_line_of_255_characters_is_accepted);
    RUN_TEST(test_overlong_line_then_next_line_normal);
    RUN_TEST(test_256_characters_is_too_long);
    RUN_TEST(test_empty_line);
    RUN_TEST(test_extra_spaces_between_arguments);
    RUN_TEST(test_all_release_keywords);
    RUN_TEST(test_unknown_command);
    RUN_TEST(test_no_argument_commands_reject_arguments);
    RUN_TEST(test_meas_decimal_and_hex);
    RUN_TEST(test_meas_range);
    RUN_TEST(test_meas_invalid_numbers);
    RUN_TEST(test_gain_arguments);
    RUN_TEST(test_chen_range);
    RUN_TEST(test_eeprom_range_inside_eeprom);
    RUN_TEST(test_debug_verbs);
    RUN_TEST(test_debug_check_and_suite);
    RUN_TEST(test_release_parser_rejects_debug_verbs);
    RUN_TEST(test_is_abort);
    RUN_TEST(test_every_error_code_text);
    return UNITY_END();
}
