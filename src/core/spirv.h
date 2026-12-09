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

// M2: rewrite each store to a single vec4 fragment output so it becomes
//   out = vec4(in[comp[0]], in[comp[1]], in[comp[2]], in[comp[3]]);
// Component values 0..3 select R,G,B,A; 4 is constant 1.0 and 5 is 0.0.
// `require_present_signature` only patches modules that look like the DXVK
// present blit (fragment stage, one vec4 output, OpImageFetch). The caller can
// narrow this down further with an explicit SPIR-V hash.
struct SpirvSwizzleResult {
  bool parsed = false;
  bool changed = false;
  bool present_like = false;
  std::string reason;
  std::vector<uint32_t> code;
};

SpirvSwizzleResult spirv_swizzle_fragment_output(const void* data, size_t size,
                                                 const uint8_t comp[4],
                                                 bool require_present_signature);

std::string spirv_capability_name(uint32_t capability);
std::string spirv_execution_model_name(uint32_t model);

// Human-readable module version, e.g. "1.6".
std::string spirv_version_string(uint32_t version);

}  // namespace pvrmine
