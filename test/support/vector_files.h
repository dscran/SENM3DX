// Helpers for host tests that read the shared test vectors under test/vectors/.
// Paths are relative to the project directory (PlatformIO runs native tests there).
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace vectors {

inline std::vector<uint8_t> readBinary(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

inline std::string readText(const std::string& path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// Value of a string field: "key": "value". Empty if missing.
inline std::string jsonString(const std::string& json, const std::string& key) {
    const std::string pattern = "\"" + key + "\": \"";
    const size_t start = json.find(pattern);
    if (start == std::string::npos) {
        return "";
    }
    const size_t valueStart = start + pattern.size();
    return json.substr(valueStart, json.find('"', valueStart) - valueStart);
}

// The first `count` integers after "key": (flattens nested arrays). Fewer if missing.
inline std::vector<long> jsonInts(const std::string& json, const std::string& key, size_t count) {
    std::vector<long> values;
    size_t pos = json.find("\"" + key + "\":");
    if (pos == std::string::npos) {
        return values;
    }
    const char* cursor = json.c_str() + pos + key.size() + 3;
    while (values.size() < count && *cursor != '\0') {
        if (*cursor == '-' || (*cursor >= '0' && *cursor <= '9')) {
            char* end = nullptr;
            values.push_back(std::strtol(cursor, &end, 10));
            cursor = end;
        } else {
            ++cursor;
        }
    }
    return values;
}

}  // namespace vectors
