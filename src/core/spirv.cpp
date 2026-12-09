#include "core/spirv.h"

#include <cstring>
#include <sstream>
#include <unordered_map>

namespace pvrmine {
namespace {

constexpr uint32_t kMagic = 0x07230203u;
constexpr uint32_t kOpExtension = 10;
constexpr uint32_t kOpEntryPoint = 15;
constexpr uint32_t kOpCapability = 17;

struct Instruction {
  uint16_t opcode = 0;
  uint16_t word_count = 0;
  const uint32_t* words = nullptr;
};

bool next_instruction(const uint32_t* code, size_t word_count, size_t* cursor, Instruction* out) {
  if (*cursor >= word_count) return false;
  const uint32_t first = code[*cursor];
  const uint16_t wc = static_cast<uint16_t>(first >> 16);
  const uint16_t op = static_cast<uint16_t>(first & 0xffffu);
  if (wc == 0 || *cursor + wc > word_count) return false;
  out->opcode = op;
  out->word_count = wc;
  out->words = code + *cursor;
  *cursor += wc;
  return true;
}

std::string read_literal(const uint32_t* words, uint16_t word_count, uint16_t first_word_index) {
  std::string out;
  for (uint16_t i = first_word_index; i < word_count; ++i) {
    const uint32_t w = words[i];
    for (int shift = 0; shift < 32; shift += 8) {
      const char c = static_cast<char>((w >> shift) & 0xffu);
      if (c == '\0') return out;
      out.push_back(c);
    }
  }
  return out;
}

}  // namespace

bool SpirvInfo::has(uint32_t capability) const {
  for (uint32_t c : capabilities) {
    if (c == capability) return true;
  }
  return false;
}

bool spirv_analyze(const void* data, size_t size, SpirvInfo& out) {
  out = SpirvInfo{};
  if (!data || size < 5 * sizeof(uint32_t) || (size % sizeof(uint32_t)) != 0) {
    out.parse_error = "not a SPIR-V blob (size)";
    return false;
  }
  const uint32_t* code = static_cast<const uint32_t*>(data);
  const size_t words = size / sizeof(uint32_t);
  if (code[0] != kMagic) {
    out.parse_error = "bad SPIR-V magic (maybe wrong endianness)";
    return false;
  }

  out.version = code[1];
  out.generator = code[2];
  out.bound = code[3];

  size_t cursor = 5;
  Instruction ins;
  while (next_instruction(code, words, &cursor, &ins)) {
    switch (ins.opcode) {
      case kOpCapability:
        if (ins.word_count >= 2) out.capabilities.push_back(ins.words[1]);
        break;
      case kOpExtension:
        if (ins.word_count >= 2) out.extensions.push_back(read_literal(ins.words, ins.word_count, 1));
        break;
      case kOpEntryPoint: {
        if (ins.word_count >= 4) {
          SpirvEntryPoint ep;
          ep.execution_model = ins.words[1];
          ep.id = ins.words[2];
          ep.name = read_literal(ins.words, ins.word_count, 3);
          ep.model_name = spirv_execution_model_name(ep.execution_model);
          out.entry_points.push_back(std::move(ep));
        }
        break;
      }
      default:
        break;
    }
  }

  if (cursor != words) {
    out.parse_error = "truncated instruction stream";
    return false;
  }
  out.valid = true;
  return true;
}

std::string spirv_capability_name(uint32_t capability) {
  switch (capability) {
    case 0: return "Matrix";
    case 1: return "Shader";
    case 2: return "Geometry";
    case 3: return "Tessellation";
    case 4: return "Addresses";
    case 5: return "Linkage";
    case 6: return "Kernel";
    case 7: return "Vector16";
    case 8: return "Float16Buffer";
    case 9: return "Float16";
    case 10: return "Float64";
    case 11: return "Int64";
    case 12: return "Int64Atomics";
    case 13: return "ImageBasic";
    case 14: return "ImageReadWrite";
    case 15: return "ImageMipmap";
    case 17: return "Pipes";
    case 18: return "Groups";
    case 19: return "DeviceEnqueue";
    case 20: return "LiteralSampler";
    case 21: return "AtomicStorage";
    case 22: return "Int16";
    case 23: return "TessellationPointSize";
    case 24: return "GeometryPointSize";
    case 25: return "ImageGatherExtended";
    case 27: return "StorageImageMultisample";
    case 28: return "UniformBufferArrayDynamicIndexing";
    case 29: return "SampledImageArrayDynamicIndexing";
    case 30: return "StorageBufferArrayDynamicIndexing";
    case 31: return "StorageImageArrayDynamicIndexing";
    case 32: return "ClipDistance";
    case 33: return "CullDistance";
    case 34: return "ImageCubeArray";
    case 35: return "SampleRateShading";
    case 36: return "ImageRect";
    case 37: return "SampledRect";
    case 38: return "GenericPointer";
    case 39: return "Int8";
    case 40: return "InputAttachment";
    case 41: return "SparseResidency";
    case 42: return "MinLod";
    case 43: return "Sampled1D";
    case 44: return "Image1D";
    case 45: return "SampledCubeArray";
    case 46: return "SampledBuffer";
    case 47: return "ImageBuffer";
    case 48: return "ImageMSArray";
    case 49: return "StorageImageExtendedFormats";
    case 50: return "ImageQuery";
    case 51: return "DerivativeControl";
    case 52: return "InterpolationFunction";
    case 53: return "TransformFeedback";
    case 54: return "GeometryStreams";
    case 55: return "StorageImageReadWithoutFormat";
    case 56: return "StorageImageWriteWithoutFormat";
    case 57: return "MultiViewport";
    case 58: return "SubgroupDispatch";
    case 59: return "NamedBarrier";
    case 60: return "PipeStorage";
    case 61: return "GroupNonUniform";
    case 62: return "GroupNonUniformVote";
    case 63: return "GroupNonUniformArithmetic";
    case 64: return "GroupNonUniformBallot";
    case 65: return "GroupNonUniformShuffle";
    case 66: return "GroupNonUniformShuffleRelative";
    case 67: return "GroupNonUniformClustered";
    case 68: return "GroupNonUniformQuad";
    case 69: return "ShaderLayer";
    case 70: return "ShaderViewportIndex";
    case 71: return "UniformDecoration";
    case 4422: return "FragmentShadingRateKHR";
    case 4423: return "SubgroupBallotKHR";
    case 4427: return "DrawParameters";
    case 4431: return "SubgroupVoteKHR";
    case 4433: return "StorageBuffer16BitAccess";
    case 4434: return "UniformAndStorageBuffer16BitAccess";
    case 4435: return "StoragePushConstant16";
    case 4436: return "StorageInputOutput16";
    case 4437: return "DeviceGroup";
    case 4439: return "MultiView";
    case 4441: return "VariablePointersStorageBuffer";
    case 4442: return "VariablePointers";
    case 4447: return "SampleMaskPostDepthCoverage";
    case 4448: return "StorageBuffer8BitAccess";
    case 4449: return "UniformAndStorageBuffer8BitAccess";
    case 4450: return "StoragePushConstant8";
    case 4464: return "DenormPreserve";
    case 4465: return "DenormFlushToZero";
    case 4466: return "SignedZeroInfNanPreserve";
    case 4467: return "RoundingModeRTE";
    case 4468: return "RoundingModeRTZ";
    case 4471: return "RayQueryProvisionalKHR";
    case 4472: return "RayQueryKHR";
    case 4478: return "RayTraversalPrimitiveCullingKHR";
    case 4479: return "RayTracingKHR";
    case 5301: return "ShaderNonUniform";
    case 5302: return "RuntimeDescriptorArray";
    case 5303: return "StorageTexelBufferArrayDynamicIndexing";
    case 5304: return "UniformTexelBufferArrayDynamicIndexing";
    case 5305: return "StorageBufferArrayNonUniformIndexing";
    case 5306: return "UniformBufferArrayNonUniformIndexing";
    case 5307: return "SampledImageArrayNonUniformIndexing";
    case 5308: return "StorageImageArrayNonUniformIndexing";
    case 5309: return "StorageTexelBufferArrayNonUniformIndexing";
    case 5310: return "UniformTexelBufferArrayNonUniformIndexing";
    default: break;
  }
  return "Capability#" + std::to_string(capability);
}

std::string spirv_execution_model_name(uint32_t model) {
  switch (model) {
    case 0: return "Vertex";
    case 1: return "TessellationControl";
    case 2: return "TessellationEvaluation";
    case 3: return "Geometry";
    case 4: return "Fragment";
    case 5: return "GLCompute";
    case 6: return "Kernel";
    case 5267: return "TaskNV";
    case 5268: return "MeshNV";
    case 5313: return "RayGenerationKHR";
    case 5314: return "IntersectionKHR";
    case 5315: return "AnyHitKHR";
    case 5316: return "ClosestHitKHR";
    case 5317: return "MissKHR";
    case 5318: return "CallableKHR";
    default: break;
  }
  return "ExecutionModel#" + std::to_string(model);
}

std::string spirv_version_string(uint32_t version) {
  const uint32_t major = (version >> 16) & 0xffu;
  const uint32_t minor = (version >> 8) & 0xffu;
  return std::to_string(major) + "." + std::to_string(minor);
}

// ---------------------------------------------------------------------------
// M2 output swizzle
// ---------------------------------------------------------------------------
namespace {

constexpr uint16_t kSwzOpEntryPoint = 15;
constexpr uint16_t kSwzOpTypeFloat = 22;
constexpr uint16_t kSwzOpTypeVector = 23;
constexpr uint16_t kSwzOpTypePointer = 32;
constexpr uint16_t kSwzOpConstant = 43;
constexpr uint16_t kSwzOpFunction = 54;
constexpr uint16_t kSwzOpVariable = 59;
constexpr uint16_t kSwzOpStore = 62;
constexpr uint16_t kSwzOpDecorate = 71;
constexpr uint16_t kSwzOpCompositeConstruct = 80;
constexpr uint16_t kSwzOpCompositeExtract = 81;
constexpr uint16_t kSwzOpImageFetch = 95;
constexpr uint32_t kSwzStorageOutput = 3;
constexpr uint32_t kSwzDecorationBuiltIn = 11;
constexpr uint32_t kSwzDecorationLocation = 30;
constexpr uint32_t kSwzExecutionFragment = 4;

struct SwzPointer {
  uint32_t storage = 0;
  uint32_t pointee = 0;
};

void emit_instruction(std::vector<uint32_t>& code, uint16_t opcode, uint16_t word_count) {
  code.push_back((static_cast<uint32_t>(word_count) << 16) | opcode);
}

}  // namespace

SpirvSwizzleResult spirv_swizzle_fragment_output(const void* data, size_t size,
                                                 const uint8_t comp[4],
                                                 bool require_present_signature) {
  SpirvSwizzleResult out;
  if (!data || !comp || size < 5 * sizeof(uint32_t) || (size % sizeof(uint32_t)) != 0) {
    out.reason = "not a SPIR-V blob";
    return out;
  }
  const uint32_t* code = static_cast<const uint32_t*>(data);
  const size_t words = size / sizeof(uint32_t);
  if (code[0] != 0x07230203u) {
    out.reason = "bad magic";
    return out;
  }
  out.parsed = true;
  out.code.assign(code, code + words);

  std::unordered_map<uint32_t, SwzPointer> pointers;
  std::unordered_map<uint32_t, int32_t> locations;
  std::unordered_map<uint32_t, int32_t> builtins;
  std::vector<std::pair<uint32_t, uint32_t>> output_candidates;  // var, pointee

  // Present-signature fingerprint data. The DXVK present blit shader has a
  // very small resource footprint: one PushConstant block, one (or two, with
  // the gamma LUT) UniformConstant sampled images, no other buffers/images,
  // and only built-in fragment inputs. Game pixel shaders sampled with
  // OpImageFetch look superficially similar but declare many Uniform/Storage
  // resources and varying inputs, so they must not match.
  std::unordered_map<uint32_t, uint32_t> image_dim;       // image type -> Dim
  std::unordered_map<uint32_t, bool> image_ms;            // image type -> MS
  std::unordered_map<uint32_t, uint32_t> sampled_image;   // sampled-image type -> image type
  bool has_push_constant = false;
  bool has_other_resources = false;
  bool has_nonbuiltin_input = false;
  bool has_ms_image = false;
  uint32_t sampled_image_vars = 0;

  bool fragment = false;
  bool has_fetch = false;
  uint32_t float_type = 0;
  uint32_t vec4_type = 0;

  size_t cursor = 5;
  while (cursor < words) {
    const uint32_t first = code[cursor];
    const uint16_t wc = static_cast<uint16_t>(first >> 16);
    const uint16_t op = static_cast<uint16_t>(first & 0xffffu);
    if (wc == 0 || cursor + wc > words) {
      out.reason = "truncated instruction stream";
      out.parsed = false;
      return out;
    }
    const uint32_t* w = code + cursor;
    switch (op) {
      case kSwzOpEntryPoint:
        if (wc >= 4 && w[1] == kSwzExecutionFragment) fragment = true;
        break;
      case kSwzOpDecorate:
        if (wc >= 3) {
          if (w[2] == kSwzDecorationLocation && wc >= 4) {
            locations[w[1]] = static_cast<int32_t>(w[3]);
          } else if (w[2] == kSwzDecorationBuiltIn && wc >= 4) {
            builtins[w[1]] = static_cast<int32_t>(w[3]);
          }
        }
        break;
      case kSwzOpTypeFloat:
        if (wc >= 3 && w[2] == 32) float_type = w[1];
        break;
      case kSwzOpTypeVector:
        if (wc >= 4 && w[3] == 4 && float_type != 0 && w[2] == float_type) vec4_type = w[1];
        break;
      case kSwzOpTypePointer:
        if (wc >= 4) pointers[w[1]] = SwzPointer{w[2], w[3]};
        break;
      case 25:  // OpTypeImage: result sampledType Dim Depth Arrayed MS Sampled [Format]
        if (wc >= 8) {
          image_dim[w[1]] = w[3];
          image_ms[w[1]] = w[6] != 0;
        }
        break;
      case 27:  // OpTypeSampledImage: result imageType
        if (wc >= 3) sampled_image[w[1]] = w[2];
        break;
      case kSwzOpVariable: {
        if (wc < 4) break;
        const uint32_t storage = w[3];
        const uint32_t var_id = w[2];
        uint32_t pointee = 0;
        const auto ptr = pointers.find(w[1]);
        if (ptr != pointers.end()) pointee = ptr->second.pointee;
        if (storage == kSwzStorageOutput) {
          if (ptr != pointers.end() && vec4_type != 0 && ptr->second.pointee == vec4_type) {
            output_candidates.emplace_back(var_id, ptr->second.pointee);
          }
        } else if (storage == 9) {  // PushConstant
          has_push_constant = true;
        } else if (storage == 0) {  // UniformConstant: sampled image?
          uint32_t image_type = 0;
          const auto si = sampled_image.find(pointee);
          if (si != sampled_image.end()) image_type = si->second;
          if (image_type == 0 && image_dim.find(pointee) != image_dim.end()) {
            image_type = pointee;
          }
          if (image_type != 0 && image_dim[image_type] != 6 /* Buffer/texel */) {
            ++sampled_image_vars;
            const auto ms = image_ms.find(image_type);
            if (ms != image_ms.end() && ms->second) has_ms_image = true;
          } else {
            has_other_resources = true;
          }
        } else if (storage == 2 || storage == 12) {  // Uniform / StorageBuffer
          has_other_resources = true;
        } else if (storage == 1) {  // Input: only built-ins in the present shader
          if (builtins.find(var_id) == builtins.end()) has_nonbuiltin_input = true;
        }
        break;
      }
      case kSwzOpImageFetch:
        has_fetch = true;
        break;
      default:
        break;
    }
    cursor += wc;
  }

  out.present_like = fragment && has_fetch && output_candidates.size() == 1 && has_push_constant &&
                     sampled_image_vars >= 1 && sampled_image_vars <= 2 && !has_other_resources &&
                     !has_nonbuiltin_input && !has_ms_image;

  // Keep only the first colour output. MRT attachments other than location 0
  // are game rendering targets, not the presented image.
  uint32_t output_var = 0;
  for (const auto& candidate : output_candidates) {
    const auto loc = locations.find(candidate.first);
    const auto bi = builtins.find(candidate.first);
    if (bi != builtins.end()) continue;
    if (loc != locations.end() && loc->second != 0) continue;
    output_var = candidate.first;
    break;
  }
  if (!fragment) {
    out.reason = "not a fragment shader";
    return out;
  }
  if (output_var == 0) {
    out.reason = "no single vec4 location-0 output";
    return out;
  }
  if (require_present_signature && !out.present_like) {
    out.reason = "does not match the present-shader signature";
    return out;
  }
  if (float_type == 0 || vec4_type == 0) {
    out.reason = "no float/vec4 type";
    return out;
  }

  uint32_t next_id = code[3] == 0 ? 1u : code[3];

  struct GlobalInsert {
    std::vector<uint32_t> words;
    uint32_t id = 0;
  };
  std::vector<GlobalInsert> globals;
  auto add_global = [&](std::vector<uint32_t> ins, uint32_t id) -> uint32_t {
    globals.push_back(GlobalInsert{std::move(ins), id});
    return id;
  };

  std::unordered_map<uint32_t, uint32_t> float_constants;
  for (int i = 0; i < 4; ++i) {
    const uint8_t c = comp[i];
    if (c == 4 || c == 5) {
      if (float_constants.find(c) == float_constants.end()) {
        const uint32_t id = next_id++;
        std::vector<uint32_t> ins;
        emit_instruction(ins, kSwzOpConstant, 4);
        ins.push_back(float_type);
        ins.push_back(id);
        ins.push_back(c == 4 ? 0x3f800000u : 0x00000000u);
        add_global(std::move(ins), id);
        float_constants[c] = id;
      }
    }
  }

  std::vector<uint32_t> rebuilt;
  rebuilt.reserve(words);
  rebuilt.insert(rebuilt.end(), code, code + 5);
  bool inserted_globals = false;
  bool changed = false;

  cursor = 5;
  while (cursor < words) {
    const uint32_t first = code[cursor];
    const uint16_t wc = static_cast<uint16_t>(first >> 16);
    const uint16_t op = static_cast<uint16_t>(first & 0xffffu);

    if (!inserted_globals && op == kSwzOpFunction) {
      for (const auto& global : globals) {
        rebuilt.insert(rebuilt.end(), global.words.begin(), global.words.end());
      }
      inserted_globals = true;
    }

    if (op == kSwzOpStore && wc >= 3 && code[cursor + 1] == output_var) {
      const uint32_t value = code[cursor + 2];
      uint32_t constituents[4] = {0, 0, 0, 0};
      for (int i = 0; i < 4; ++i) {
        const uint8_t c = comp[i];
        if (c < 4) {
          const uint32_t id = next_id++;
          // OpCompositeExtract %float %id %value c
          const uint32_t w0 = (5u << 16) | kSwzOpCompositeExtract;
          rebuilt.push_back(w0);
          rebuilt.push_back(float_type);
          rebuilt.push_back(id);
          rebuilt.push_back(value);
          rebuilt.push_back(c);  // OpCompositeExtract index is a literal, not an id.
          constituents[i] = id;
        } else {
          constituents[i] = float_constants[c];
        }
      }
      const uint32_t new_value = next_id++;
      // OpCompositeConstruct %v4float %id %r %g %b %a
      rebuilt.push_back((7u << 16) | kSwzOpCompositeConstruct);
      rebuilt.push_back(vec4_type);
      rebuilt.push_back(new_value);
      for (int i = 0; i < 4; ++i) rebuilt.push_back(constituents[i]);
      // OpStore %output %new_value
      rebuilt.push_back((3u << 16) | kSwzOpStore);
      rebuilt.push_back(output_var);
      rebuilt.push_back(new_value);
      changed = true;
    } else {
      rebuilt.insert(rebuilt.end(), code + cursor, code + cursor + wc);
    }
    cursor += wc;
  }

  if (!inserted_globals) {
    // No OpFunction: leave byte-identical and do not pretend it was patched.
    out.reason = "no function body";
    out.changed = false;
    return out;
  }

  rebuilt[3] = next_id;
  out.code = std::move(rebuilt);
  out.changed = changed;
  if (!changed) out.reason = "no store to the selected output";
  return out;
}

}  // namespace pvrmine
