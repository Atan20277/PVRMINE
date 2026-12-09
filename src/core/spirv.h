#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pvrmine {

struct SpirvEntryPoint {
  uint32_t execution_model = 0;
  uint32_t id = 0;
  std::string name;
  std::string model_name;
};

struct SpirvInfo {
  bool valid = false;
  uint32_t version = 0;
  uint32_t generator = 0;
  uint32_t bound = 0;
  std::string parse_error;

  std::vector<uint32_t> capabilities;
  std::vector<std::string> extensions;
  std::vector<SpirvEntryPoint> entry_points;

  bool has(uint32_t capability) const;
};

bool spirv_analyze(const void* data, size_t size, SpirvInfo& out);

std::string spirv_capability_name(uint32_t capability);
std::string spirv_execution_model_name(uint32_t model);

// Human-readable module version, e.g. "1.6".
std::string spirv_version_string(uint32_t version);

}  // namespace pvrmine
