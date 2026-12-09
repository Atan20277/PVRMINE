#include "common/json.h"
#include "core/format.h"
#include "core/spirv.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace pvrmine;

namespace {

int g_failures = 0;

void check(bool condition, const char* what) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", what);
  ++g_failures;
}

void check_equal(const std::string& actual, const std::string& expected, const char* what) {
  if (actual == expected) return;
  std::fprintf(stderr, "FAIL: %s\n  expected: %s\n  actual:   %s\n", what, expected.c_str(),
               actual.c_str());
  ++g_failures;
}

std::vector<uint32_t> make_spirv() {
  std::vector<uint32_t> words;
  words.push_back(0x07230203);  // magic
  words.push_back(0x00010000);  // version 1.0
  words.push_back(0);           // generator
  words.push_back(2);           // bound
  words.push_back(0);           // schema
  words.push_back((2u << 16) | 17u);  // OpCapability
  words.push_back(1u);                // Shader
  words.push_back((2u << 16) | 17u);  // OpCapability
  words.push_back(11u);               // Int64
  // OpEntryPoint Fragment id=1 "main"
  words.push_back((5u << 16) | 15u);
  words.push_back(4u);  // ExecutionModel Fragment
  words.push_back(1u);  // id
  words.push_back(static_cast<uint32_t>('m') | (static_cast<uint32_t>('a') << 8) |
                  (static_cast<uint32_t>('i') << 16) | (static_cast<uint32_t>('n') << 24));
  words.push_back(0u);
  return words;
}

void test_json() {
  check_equal(json_escape("a\"b\\c\n"), "a\\\"b\\\\c\\n", "json_escape");
  check_equal(json_string("x"), "\"x\"", "json_string");
  check_equal(json_bool(true), "true", "json_bool");
  check_equal(json_u32(42), "42", "json_u32");
  check_equal(json_u64(1ull << 40), "1099511627776", "json_u64");
  const std::string values[] = {"1", "2", "3"};
  check_equal(json_array(values, 3), "[1,2,3]", "json_array");
}

void test_formats() {
  check_equal(format_name(VK_FORMAT_B8G8R8A8_UNORM), "VK_FORMAT_B8G8R8A8_UNORM", "format_name BGRA8");
  check_equal(format_name(VK_FORMAT_D24_UNORM_S8_UINT), "VK_FORMAT_D24_UNORM_S8_UINT", "format_name D24S8");
  check_equal(tiling_name(VK_IMAGE_TILING_OPTIMAL), "OPTIMAL", "tiling_name");
  check_equal(sample_count_name(VK_SAMPLE_COUNT_4_BIT), "4x", "sample_count_name");
}

void test_spirv() {
  std::vector<uint32_t> words = make_spirv();
  SpirvInfo info;
  check(spirv_analyze(words.data(), words.size() * sizeof(uint32_t), info), "spirv_analyze valid");
  check(info.valid, "spirv valid flag");
  check(info.version == 0x00010000, "spirv version");
  check(info.capabilities.size() == 2, "spirv capability count");
  check(info.has(1), "spirv has Shader");
  check(info.has(11), "spirv has Int64");
  check(info.entry_points.size() == 1, "spirv entry point count");
  check(info.entry_points[0].name == "main", "spirv entry point name");
  check(info.entry_points[0].model_name == "Fragment", "spirv entry point model");
  check_equal(spirv_capability_name(11), "Int64", "spirv capability name");

  uint32_t bad[] = {0, 0, 0, 0, 0};
  SpirvInfo bad_info;
  check(!spirv_analyze(bad, sizeof(bad), bad_info), "spirv_analyze rejects bad magic");
  check(!bad_info.valid, "spirv bad invalid flag");

  std::vector<uint32_t> truncated = make_spirv();
  truncated.pop_back();
  SpirvInfo truncated_info;
  check(!spirv_analyze(truncated.data(), truncated.size() * sizeof(uint32_t), truncated_info),
        "spirv_analyze rejects truncated module");
}

}  // namespace

int main() {
  test_json();
  test_formats();
  test_spirv();
  if (g_failures) {
    std::fprintf(stderr, "%d test(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all pvrmine host tests passed\n");
  return 0;
}
