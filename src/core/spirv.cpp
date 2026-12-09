#include "core/spirv.h"

#include <cstring>
#include <sstream>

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

}  // namespace pvrmine
