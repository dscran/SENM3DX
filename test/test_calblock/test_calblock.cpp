#include <unity.h>

#include <string>
#include <vector>

#include "../support/vector_files.h"
#include "calblock.h"

using calblock::Status;
using senm3dx::kAxisX;
using senm3dx::kAxisY;
using senm3dx::kAxisZ;

namespace {

const std::string kVectorDir = "test/vectors/calblock/";

std::vector<uint8_t> loadVector(const char* name) {
    std::vector<uint8_t> data = vectors::readBinary(kVectorDir + name + ".bin");
    TEST_ASSERT_EQUAL_MESSAGE(calblock::kBlockLengthV1, data.size(), name);
    return data;
}

Status statusFromName(const std::string& name) {
    if (name == "valid") {
        return Status::kValid;
    }
    if (name == "absent") {
        return Status::kAbsent;
    }
    return Status::kCorrupt;
}

calblock::ParseResult parseVector(const char* name) {
    const std::vector<uint8_t> data = loadVector(name);
    return calblock::parse(data.data(), data.size());
}

void writeU16(std::vector<uint8_t>& data, size_t offset, uint16_t value) {
    data[offset] = static_cast<uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<uint8_t>(value >> 8);
}

void refreshCrc(std::vector<uint8_t>& data) {
    writeU16(data, 58, calblock::crc16CcittFalse(data.data(), 58));
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- CRC ---

void test_crc_check_value() {
    const char* text = "123456789";
    TEST_ASSERT_EQUAL_HEX16(0x29B1, calblock::crc16CcittFalse(reinterpret_cast<const uint8_t*>(text), 9));
}

void test_crc_empty_is_init() {
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, calblock::crc16CcittFalse(nullptr, 0));
}

// --- vector files: classification from the .json next to each .bin ---

void test_vectors_classification() {
    const char* names[] = {"valid", "erased", "flipped_byte", "version2", "length121"};
    for (const char* name : names) {
        const std::string json = vectors::readText(kVectorDir + name + ".json");
        const std::string expected = vectors::jsonString(json, "classification");
        TEST_ASSERT_FALSE_MESSAGE(expected.empty(), name);
        TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(statusFromName(expected)),
                                  static_cast<int>(parseVector(name).status), name);
    }
}

void test_valid_vector_decodes_json_fields() {
    const std::string json = vectors::readText(kVectorDir + "valid.json");
    const calblock::ParseResult result = parseVector("valid");
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kValid), static_cast<int>(result.status));

    const std::vector<long> offsets = vectors::jsonInts(json, "offset", 12);
    const std::vector<long> sens = vectors::jsonInts(json, "sens", 12);
    TEST_ASSERT_EQUAL(12, offsets.size());
    TEST_ASSERT_EQUAL(12, sens.size());
    for (size_t i = 0; i < 12; ++i) {
        TEST_ASSERT_EQUAL(offsets[i], result.block.offset[i / 3][i % 3]);
        TEST_ASSERT_EQUAL(sens[i], result.block.sens[i / 3][i % 3]);
    }
    TEST_ASSERT_EQUAL(vectors::jsonInts(json, "cal_date_days", 1).at(0), result.block.calDateDays);
    TEST_ASSERT_EQUAL(vectors::jsonInts(json, "temp_zero", 1).at(0), result.block.tempZero);
    TEST_ASSERT_EQUAL(vectors::jsonInts(json, "temp_sens", 1).at(0), result.block.tempSens);
}

// --- spec scenarios ---

void test_offset_index_axis_y_gain2_at_byte_20() {
    std::vector<uint8_t> data = loadVector("valid");
    writeU16(data, 20, static_cast<uint16_t>(-1234));
    refreshCrc(data);
    const calblock::ParseResult result = calblock::parse(data.data(), data.size());
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kValid), static_cast<int>(result.status));
    TEST_ASSERT_EQUAL(-1234, result.block.offset[senm3dx::kG150][kAxisY]);
}

void test_sensitivity_encoding_1083_counts() {
    const calblock::ParseResult result = parseVector("valid");
    TEST_ASSERT_EQUAL(8300, result.block.sens[senm3dx::kG3000][kAxisX]);
}

void test_temperature_encoding() {
    const calblock::ParseResult result = parseVector("valid");
    TEST_ASSERT_EQUAL(19902, result.block.tempZero);
    TEST_ASSERT_EQUAL(17261, result.block.tempSens);
}

void test_calibration_date() {
    // 2026-11-12 = 20769 days after 1970-01-01
    TEST_ASSERT_EQUAL(20769, parseVector("valid").block.calDateDays);
}

void test_erased_is_absent() {
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kAbsent), static_cast<int>(parseVector("erased").status));
}

void test_all_ff_is_absent() {
    const std::vector<uint8_t> data(calblock::kBlockLengthV1, 0xFF);
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kAbsent),
                      static_cast<int>(calblock::parse(data.data(), data.size()).status));
}

void test_flipped_byte_is_corrupt() {
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kCorrupt),
                      static_cast<int>(parseVector("flipped_byte").status));
}

void test_every_covered_byte_flip_is_corrupt() {
    const std::vector<uint8_t> valid = loadVector("valid");
    for (size_t i = 2; i < 58; ++i) {  // bytes 0-1 are the magic: flipping them reads as absent
        std::vector<uint8_t> data = valid;
        data[i] ^= 0x01;
        TEST_ASSERT_EQUAL(static_cast<int>(Status::kCorrupt),
                          static_cast<int>(calblock::parse(data.data(), data.size()).status));
    }
}

void test_version2_is_corrupt() {
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kCorrupt), static_cast<int>(parseVector("version2").status));
}

void test_length121_is_corrupt() {
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kCorrupt), static_cast<int>(parseVector("length121").status));
}

void test_truncated_read_is_corrupt() {
    const std::vector<uint8_t> data = loadVector("valid");
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kCorrupt), static_cast<int>(calblock::parse(data.data(), 59).status));
}

void test_too_short_for_magic_is_absent() {
    const uint8_t data[1] = {0x4D};
    TEST_ASSERT_EQUAL(static_cast<int>(Status::kAbsent), static_cast<int>(calblock::parse(data, 1).status));
}

void test_z_axis_indexing() {
    const calblock::ParseResult result = parseVector("valid");
    TEST_ASSERT_EQUAL(-120, result.block.offset[senm3dx::kG15][kAxisZ]);
    TEST_ASSERT_EQUAL(5833, result.block.sens[senm3dx::kG15][kAxisZ]);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_crc_check_value);
    RUN_TEST(test_crc_empty_is_init);
    RUN_TEST(test_vectors_classification);
    RUN_TEST(test_valid_vector_decodes_json_fields);
    RUN_TEST(test_offset_index_axis_y_gain2_at_byte_20);
    RUN_TEST(test_sensitivity_encoding_1083_counts);
    RUN_TEST(test_temperature_encoding);
    RUN_TEST(test_calibration_date);
    RUN_TEST(test_erased_is_absent);
    RUN_TEST(test_all_ff_is_absent);
    RUN_TEST(test_flipped_byte_is_corrupt);
    RUN_TEST(test_every_covered_byte_flip_is_corrupt);
    RUN_TEST(test_version2_is_corrupt);
    RUN_TEST(test_length121_is_corrupt);
    RUN_TEST(test_truncated_read_is_corrupt);
    RUN_TEST(test_too_short_for_magic_is_absent);
    RUN_TEST(test_z_axis_indexing);
    return UNITY_END();
}
