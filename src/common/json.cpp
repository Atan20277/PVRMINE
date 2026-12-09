#include "common/json.h"

#include <cmath>
#include <cstdio>
#include <sstream>

namespace pvrmine {

std::string json_escape(const std::string& in) {
  std::string out;
  out.reserve(in.size() + 8);
  for (unsigned char c : in) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

std::string json_string(const std::string& in) {
  return "\"" + json_escape(in) + "\"";
}

std::string json_bool(bool value) { return value ? "true" : "false"; }

std::string json_u64(uint64_t value) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(value));
  return buf;
}

std::string json_u32(uint32_t value) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%u", value);
  return buf;
}

std::string json_i64(int64_t value) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value));
  return buf;
}

std::string json_double(double value, int precision) {
  if (!std::isfinite(value)) return "null";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", precision, value);
  return buf;
}

std::string json_array(const std::string* values, size_t count) {
  std::string out = "[";
  for (size_t i = 0; i < count; ++i) {
    if (i) out += ',';
    out += values[i];
  }
  out += ']';
  return out;
}

std::string json_array(const std::string& a) { return "[" + a + "]"; }

std::string json_array(const std::string& a, const std::string& b) {
  return "[" + a + "," + b + "]";
}

}  // namespace pvrmine
