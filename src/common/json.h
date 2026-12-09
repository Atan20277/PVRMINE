#pragma once

#include <cstdint>
#include <string>

namespace pvrmine {

// escaped contents only (no surrounding quotes)
std::string json_escape(const std::string& in);

// quoted JSON string, including the quotes
std::string json_string(const std::string& in);

std::string json_bool(bool value);
std::string json_u64(uint64_t value);
std::string json_u32(uint32_t value);
std::string json_i64(int64_t value);
std::string json_double(double value, int precision = 6);

// joins already-encoded JSON values with commas
std::string json_array(const std::string* values, size_t count);
std::string json_array(const std::string& a);
std::string json_array(const std::string& a, const std::string& b);

}  // namespace pvrmine
