#include "core/hooks.h"

#include "common/json.h"
#include "common/log.h"
#include "core/baseline.h"
#include "core/format.h"
#include "core/quirks.h"
#include "core/spirv.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace pvrmine {
namespace {

std::mutex g_shader_mutex;
std::unordered_set<uint64_t> g_seen_shaders;

// ---------------------------------------------------------------------------
// M3 registries: shader modules, pipelines, per-command-buffer state.
// All guarded by their own mutexes; draw hooks take the cmd-state snapshot
// first and the pipeline lock second, never the other way around.
// ---------------------------------------------------------------------------

std::string hex64(uint64_t v);  // defined below with fnv1a

std::mutex g_module_mutex;
std::unordered_map<VkShaderModule, uint64_t> g_modules;

// M3.2: image format registry. vkCreateImageView only sees the VkImage, and
// multi-plane (NV12) views are the prime suspect for the green video
// background, so record the format at creation time.
std::mutex g_image_mutex;
std::unordered_map<VkImage, VkFormat> g_image_formats;
// M3.3: view -> format so descriptor updates can name the texture format.
std::mutex g_view_mutex;
std::unordered_map<VkImageView, VkFormat> g_view_formats;

// M3.3: buffer/memory registry. Only used to read indirect arguments and to
// report descriptor resources; every path tolerates a missing record.
struct BufferBinding {
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkDeviceSize offset = 0;
  VkDeviceSize size = 0;
  uint32_t memory_type = UINT32_MAX;
  bool host_visible = false;
  bool host_coherent = false;
};
std::mutex g_buffer_mutex;
std::unordered_map<VkBuffer, BufferBinding> g_buffers;
std::unordered_map<VkDeviceMemory, uint32_t> g_memory_types;

// M3.3: memories the application has mapped. DXVK keeps staging buffers
// persistently mapped; calling vkMapMemory on already-mapped memory is invalid
// and calling vkUnmapMemory would invalidate DXVK's own pointer. Reading through
// the recorded mapping avoids both hazards.
struct MappedRange {
  void* ptr = nullptr;
  VkDeviceSize offset = 0;
  VkDeviceSize size = 0;
};
std::unordered_map<VkDeviceMemory, MappedRange> g_mapped_ranges;

VkFormat view_format_of(VkImageView view) {
  std::lock_guard<std::mutex> lock(g_view_mutex);
  const auto it = g_view_formats.find(view);
  return it == g_view_formats.end() ? VK_FORMAT_UNDEFINED : it->second;
}

uint64_t module_hash_of(VkShaderModule module) {
  if (!module) return 0;
  std::lock_guard<std::mutex> lock(g_module_mutex);
  const auto it = g_modules.find(module);
  return it == g_modules.end() ? 0 : it->second;
}

struct PipelineRec {
  VkPipelineBindPoint bind_point = VK_PIPELINE_BIND_POINT_GRAPHICS;
  // Indexed by stage slot: vertex, tess-control, tess-eval, geometry, fragment, compute.
  uint64_t stage_hash[6] = {0, 0, 0, 0, 0, 0};
  std::atomic<uint64_t> draws{0};
  std::atomic<uint64_t> indexed_draws{0};
  std::atomic<uint64_t> dispatches{0};
  std::atomic<uint64_t> vertices{0};
  std::atomic<uint64_t> indices{0};
  std::atomic<uint64_t> workgroups{0};
  // Last draw observed (written under g_pipeline_mutex).
  uint32_t last_vertex_count = 0;
  uint32_t last_index_count = 0;
  uint32_t last_instance_count = 0;
  uint32_t last_first_instance = 0;
  uint32_t last_first_vertex = 0;
  uint32_t last_first_index = 0;
  int32_t last_vertex_offset = 0;
  uint32_t last_indirect_count = 0;
  uint32_t last_vertex_bindings = 0;
  uint64_t last_vertex_first_offset = 0;
  uint64_t last_vertex_buffer0 = 0;
  bool last_index_bound = false;
  uint64_t last_index_offset = 0;
  uint32_t last_index_type = 0;
  // M3.3: indirect arguments read back from a host-visible buffer.
  bool indirect_args_known = false;
  uint32_t indirect_index_count = 0;
  uint32_t indirect_instance_count = 0;
  uint32_t indirect_first_index = 0;
  int32_t indirect_vertex_offset = 0;
  uint32_t indirect_first_instance = 0;
  uint32_t indirect_count_value = 0;
  uint32_t indirect_count_value_known = 0;
  uint32_t indirect_probes = 0;
  uint64_t last_sets[4] = {0, 0, 0, 0};
  uint32_t last_set_count = 0;
  uint32_t last_push_size = 0;
};

std::mutex g_pipeline_mutex;
std::unordered_map<VkPipeline, PipelineRec> g_pipelines;

struct CmdState {
  VkPipeline graphics = VK_NULL_HANDLE;
  VkPipeline compute = VK_NULL_HANDLE;
  VkDescriptorSet sets[4] = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
  uint32_t set_count = 0;
  uint32_t push_size = 0;
  uint32_t vertex_bindings = 0;
  uint64_t vertex_first_offset = 0;
  VkBuffer vertex_buffers[8] = {};
  VkDeviceSize vertex_offsets[8] = {};
  bool index_bound = false;
  uint64_t index_offset = 0;
  uint32_t index_type = 0;
};

std::mutex g_cmd_mutex;
std::unordered_map<VkCommandBuffer, CmdState> g_cmds;

int stage_slot(VkShaderStageFlagBits stage) {
  switch (stage) {
    case VK_SHADER_STAGE_VERTEX_BIT: return 0;
    case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT: return 1;
    case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT: return 2;
    case VK_SHADER_STAGE_GEOMETRY_BIT: return 3;
    case VK_SHADER_STAGE_FRAGMENT_BIT: return 4;
    case VK_SHADER_STAGE_COMPUTE_BIT: return 5;
    default: return -1;
  }
}

CmdState cmd_snapshot(VkCommandBuffer cmd) {
  std::lock_guard<std::mutex> lock(g_cmd_mutex);
  const auto it = g_cmds.find(cmd);
  return it == g_cmds.end() ? CmdState{} : it->second;
}

void flush_draw_stats() {
  const Quirks& q = quirks();
  if (!q.enabled || !q.log_draws) return;

  // Plain snapshot: PipelineRec holds atomics and cannot be copied.
  struct Row {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineBindPoint bind_point = VK_PIPELINE_BIND_POINT_GRAPHICS;
    uint64_t stage_hash[6] = {0, 0, 0, 0, 0, 0};
    uint64_t draws = 0, indexed = 0, dispatches = 0, vertices = 0, indices = 0, workgroups = 0;
    uint32_t last_vertex_count = 0, last_index_count = 0, last_instance_count = 0;
    uint32_t last_first_instance = 0, last_first_vertex = 0, last_first_index = 0;
    int32_t last_vertex_offset = 0;
    uint32_t last_indirect_count = 0;
    uint32_t last_vertex_bindings = 0;
    uint64_t last_vertex_first_offset = 0;
    uint64_t last_vertex_buffer0 = 0;
    bool last_index_bound = false;
    uint64_t last_index_offset = 0;
    uint32_t last_index_type = 0;
    bool indirect_args_known = false;
    uint32_t indirect_index_count = 0, indirect_instance_count = 0;
    uint32_t indirect_first_index = 0, indirect_first_instance = 0;
    int32_t indirect_vertex_offset = 0;
    uint32_t indirect_count_value = 0, indirect_count_value_known = 0;
    uint64_t last_sets[4] = {0, 0, 0, 0};
    uint32_t last_set_count = 0, last_push_size = 0;
  };
  std::vector<Row> rows;
  {
    std::lock_guard<std::mutex> lock(g_pipeline_mutex);
    for (auto& entry : g_pipelines) {
      PipelineRec& rec = entry.second;
      const uint64_t draws = rec.draws.exchange(0, std::memory_order_relaxed);
      const uint64_t indexed = rec.indexed_draws.exchange(0, std::memory_order_relaxed);
      const uint64_t dispatches = rec.dispatches.exchange(0, std::memory_order_relaxed);
      if (draws == 0 && indexed == 0 && dispatches == 0) continue;
      Row row;
      row.pipeline = entry.first;
      row.bind_point = rec.bind_point;
      for (int i = 0; i < 6; ++i) row.stage_hash[i] = rec.stage_hash[i];
      row.draws = draws;
      row.indexed = indexed;
      row.dispatches = dispatches;
      row.vertices = rec.vertices.exchange(0, std::memory_order_relaxed);
      row.indices = rec.indices.exchange(0, std::memory_order_relaxed);
      row.workgroups = rec.workgroups.exchange(0, std::memory_order_relaxed);
      row.last_vertex_count = rec.last_vertex_count;
      row.last_index_count = rec.last_index_count;
      row.last_instance_count = rec.last_instance_count;
      row.last_first_instance = rec.last_first_instance;
      row.last_first_vertex = rec.last_first_vertex;
      row.last_first_index = rec.last_first_index;
      row.last_vertex_offset = rec.last_vertex_offset;
      row.last_indirect_count = rec.last_indirect_count;
      row.last_vertex_bindings = rec.last_vertex_bindings;
      row.last_vertex_first_offset = rec.last_vertex_first_offset;
      row.last_vertex_buffer0 = rec.last_vertex_buffer0;
      row.last_index_bound = rec.last_index_bound;
      row.last_index_offset = rec.last_index_offset;
      row.last_index_type = rec.last_index_type;
      row.indirect_args_known = rec.indirect_args_known;
      row.indirect_index_count = rec.indirect_index_count;
      row.indirect_instance_count = rec.indirect_instance_count;
      row.indirect_first_index = rec.indirect_first_index;
      row.indirect_first_instance = rec.indirect_first_instance;
      row.indirect_vertex_offset = rec.indirect_vertex_offset;
      row.indirect_count_value = rec.indirect_count_value;
      row.indirect_count_value_known = rec.indirect_count_value_known;
      row.last_push_size = rec.last_push_size;
      row.last_set_count = rec.last_set_count;
      for (int i = 0; i < 4; ++i) row.last_sets[i] = rec.last_sets[i];
      rows.push_back(row);
    }
  }

  for (const Row& row : rows) {
    std::string stages;
    const char* names[6] = {"vertex", "tessellationControl", "tessellationEvaluation",
                            "geometry", "fragment", "compute"};
    bool first = true;
    for (int i = 0; i < 6; ++i) {
      if (!row.stage_hash[i]) continue;
      if (!first) stages += ",";
      first = false;
      stages += "\"";
      stages += names[i];
      stages += "\":";
      stages += json_string(hex64(row.stage_hash[i]));
    }
    std::string sets;
    for (uint32_t i = 0; i < row.last_set_count && i < 4; ++i) {
      if (i) sets += ",";
      sets += json_string(hex64(row.last_sets[i]));
    }

    std::string fields;
    fields += "\"pipeline\":" + json_string(hex64(static_cast<uint64_t>(
        reinterpret_cast<uintptr_t>(row.pipeline))));
    fields += ",\"bindPoint\":" +
              json_string(row.bind_point == VK_PIPELINE_BIND_POINT_COMPUTE ? "COMPUTE" : "GRAPHICS");
    fields += ",\"stages\":{" + stages + "}";
    fields += ",\"draws\":" + json_u64(row.draws);
    fields += ",\"indexedDraws\":" + json_u64(row.indexed);
    fields += ",\"dispatches\":" + json_u64(row.dispatches);
    fields += ",\"vertices\":" + json_u64(row.vertices);
    fields += ",\"indices\":" + json_u64(row.indices);
    fields += ",\"workgroups\":" + json_u64(row.workgroups);
    fields += ",\"lastVertexCount\":" + json_u32(row.last_vertex_count);
    fields += ",\"lastIndexCount\":" + json_u32(row.last_index_count);
    fields += ",\"lastInstanceCount\":" + json_u32(row.last_instance_count);
    fields += ",\"lastFirstInstance\":" + json_u32(row.last_first_instance);
    fields += ",\"lastFirstVertex\":" + json_u32(row.last_first_vertex);
    fields += ",\"lastFirstIndex\":" + json_u32(row.last_first_index);
    fields += ",\"lastVertexOffset\":" + json_i64(static_cast<int64_t>(row.last_vertex_offset));
    fields += ",\"lastIndirectCount\":" + json_u32(row.last_indirect_count);
    fields += ",\"lastVertexBindings\":" + json_u32(row.last_vertex_bindings);
    fields += ",\"lastVertexFirstOffset\":" + json_u64(row.last_vertex_first_offset);
    fields += ",\"lastVertexBuffer0\":" + json_string(hex64(row.last_vertex_buffer0));
    fields += ",\"lastIndexBound\":" + json_bool(row.last_index_bound);
    fields += ",\"lastIndexOffset\":" + json_u64(row.last_index_offset);
    fields += ",\"lastIndexType\":" + json_u32(row.last_index_type);
    fields += ",\"indirectArgsKnown\":" + json_bool(row.indirect_args_known);
    fields += ",\"lastIndirectIndexCount\":" + json_u32(row.indirect_index_count);
    fields += ",\"lastIndirectInstanceCount\":" + json_u32(row.indirect_instance_count);
    fields += ",\"lastIndirectFirstIndex\":" + json_u32(row.indirect_first_index);
    fields += ",\"lastIndirectVertexOffset\":" +
              json_i64(static_cast<int64_t>(row.indirect_vertex_offset));
    fields += ",\"lastIndirectFirstInstance\":" + json_u32(row.indirect_first_instance);
    fields += ",\"lastIndirectCountValue\":" + json_u32(row.indirect_count_value);
    fields += ",\"lastIndirectCountValueKnown\":" +
              json_bool(row.indirect_count_value_known != 0);
    fields += ",\"lastPushSize\":" + json_u32(row.last_push_size);
    fields += ",\"lastSets\":[" + sets + "]";
    log_event("draw", "summary", fields);
  }
  if (!rows.empty()) log_flush();
}

uint64_t fnv1a(const void* data, size_t size) {
  const unsigned char* p = static_cast<const unsigned char*>(data);
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < size; ++i) {
    h ^= p[i];
    h *= 1099511628211ull;
  }
  return h;
}

std::string hex64(uint64_t v) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(v));
  return buf;
}

std::string stage_flags_array(uint64_t flags) {
  std::vector<std::string> out;
  if (flags & VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT) out.push_back("\"TOP_OF_PIPE\"");
  if (flags & VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT) out.push_back("\"DRAW_INDIRECT\"");
  if (flags & VK_PIPELINE_STAGE_VERTEX_INPUT_BIT) out.push_back("\"VERTEX_INPUT\"");
  if (flags & VK_PIPELINE_STAGE_VERTEX_SHADER_BIT) out.push_back("\"VERTEX_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT) out.push_back("\"TESSELLATION_CONTROL\"");
  if (flags & VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT) out.push_back("\"TESSELLATION_EVALUATION\"");
  if (flags & VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT) out.push_back("\"GEOMETRY_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT) out.push_back("\"FRAGMENT_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT) out.push_back("\"EARLY_FRAGMENT_TESTS\"");
  if (flags & VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT) out.push_back("\"LATE_FRAGMENT_TESTS\"");
  if (flags & VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT) out.push_back("\"COLOR_ATTACHMENT_OUTPUT\"");
  if (flags & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) out.push_back("\"COMPUTE_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_TRANSFER_BIT) out.push_back("\"TRANSFER\"");
  if (flags & VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT) out.push_back("\"BOTTOM_OF_PIPE\"");
  if (flags & VK_PIPELINE_STAGE_HOST_BIT) out.push_back("\"HOST\"");
  if (flags & VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT) out.push_back("\"ALL_GRAPHICS\"");
  if (flags & VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) out.push_back("\"ALL_COMMANDS\"");
  return json_array(out.data(), out.size());
}

std::string access_flags_array(uint64_t flags) {
  std::vector<std::string> out;
  if (flags & VK_ACCESS_INDIRECT_COMMAND_READ_BIT) out.push_back("\"INDIRECT_READ\"");
  if (flags & VK_ACCESS_INDEX_READ_BIT) out.push_back("\"INDEX_READ\"");
  if (flags & VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT) out.push_back("\"VERTEX_ATTRIBUTE_READ\"");
  if (flags & VK_ACCESS_UNIFORM_READ_BIT) out.push_back("\"UNIFORM_READ\"");
  if (flags & VK_ACCESS_INPUT_ATTACHMENT_READ_BIT) out.push_back("\"INPUT_ATTACHMENT_READ\"");
  if (flags & VK_ACCESS_SHADER_READ_BIT) out.push_back("\"SHADER_READ\"");
  if (flags & VK_ACCESS_SHADER_WRITE_BIT) out.push_back("\"SHADER_WRITE\"");
  if (flags & VK_ACCESS_COLOR_ATTACHMENT_READ_BIT) out.push_back("\"COLOR_ATTACHMENT_READ\"");
  if (flags & VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT) out.push_back("\"COLOR_ATTACHMENT_WRITE\"");
  if (flags & VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT) out.push_back("\"DEPTH_STENCIL_READ\"");
  if (flags & VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT) out.push_back("\"DEPTH_STENCIL_WRITE\"");
  if (flags & VK_ACCESS_TRANSFER_READ_BIT) out.push_back("\"TRANSFER_READ\"");
  if (flags & VK_ACCESS_TRANSFER_WRITE_BIT) out.push_back("\"TRANSFER_WRITE\"");
  if (flags & VK_ACCESS_HOST_READ_BIT) out.push_back("\"HOST_READ\"");
  if (flags & VK_ACCESS_HOST_WRITE_BIT) out.push_back("\"HOST_WRITE\"");
  if (flags & VK_ACCESS_MEMORY_READ_BIT) out.push_back("\"MEMORY_READ\"");
  if (flags & VK_ACCESS_MEMORY_WRITE_BIT) out.push_back("\"MEMORY_WRITE\"");
  return json_array(out.data(), out.size());
}

std::string extent_array(const VkExtent3D& extent) {
  return json_array(json_u32(extent.width), json_array(json_u32(extent.height), json_u32(extent.depth)));
}

bool json_bool_env(const char* name, bool fallback) {
  return env_flag(name, fallback);
}

VkResult query_image_support(DeviceCtx* dev, const VkImageCreateInfo* ci,
                             VkImageFormatProperties* out) {
  if (!dev || !dev->inst) return VK_ERROR_INITIALIZATION_FAILED;
  const InstanceDispatch& down = dev->inst->down;
  if (down.GetPhysicalDeviceImageFormatProperties2) {
    VkPhysicalDeviceImageFormatInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
    info.format = ci->format;
    info.type = ci->imageType;
    info.tiling = ci->tiling;
    info.usage = ci->usage;
    info.flags = ci->flags;

    VkImageFormatProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
    const VkResult result =
        down.GetPhysicalDeviceImageFormatProperties2(dev->physical, &info, &props);
    if (out) *out = props.imageFormatProperties;
    return result;
  }
  if (down.GetPhysicalDeviceImageFormatProperties) {
    return down.GetPhysicalDeviceImageFormatProperties(dev->physical, ci->format, ci->imageType,
                                                       ci->tiling, ci->usage, ci->flags, out);
  }
  return VK_ERROR_EXTENSION_NOT_PRESENT;
}

std::string result_name(VkResult result) {
  switch (result) {
    case VK_SUCCESS: return "SUCCESS";
    case VK_ERROR_FORMAT_NOT_SUPPORTED: return "FORMAT_NOT_SUPPORTED";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "EXTENSION_NOT_PRESENT";
    case VK_ERROR_INITIALIZATION_FAILED: return "INITIALIZATION_FAILED";
    default: return "VkResult#" + std::to_string(static_cast<int>(result));
  }
}

std::string shader_issues(const SpirvInfo& info, const DeviceCtx* dev) {
  std::vector<std::string> issues;
  if (!dev || !dev->features_valid) return json_array(issues.data(), issues.size());
  const VkPhysicalDeviceFeatures& f = dev->features;

  auto need = [&](uint32_t capability, bool supported, const char* feature) {
    if (info.has(capability) && !supported) {
      issues.push_back(json_string(std::string(spirv_capability_name(capability)) +
                                   " but device feature " + feature + " is false"));
    }
  };

  need(2, f.geometryShader, "geometryShader");
  need(3, f.tessellationShader, "tessellationShader");
  need(10, f.shaderFloat64, "shaderFloat64");
  need(11, f.shaderInt64, "shaderInt64");
  need(22, f.shaderInt16, "shaderInt16");
  need(25, f.shaderImageGatherExtended, "shaderImageGatherExtended");
  need(27, f.shaderStorageImageMultisample, "shaderStorageImageMultisample");
  need(41, f.shaderResourceResidency, "shaderResourceResidency");
  need(42, f.shaderResourceMinLod, "shaderResourceMinLod");
  need(49, f.shaderStorageImageExtendedFormats, "shaderStorageImageExtendedFormats");
  need(55, f.shaderStorageImageReadWithoutFormat, "shaderStorageImageReadWithoutFormat");
  need(56, f.shaderStorageImageWriteWithoutFormat, "shaderStorageImageWriteWithoutFormat");
  need(57, f.multiViewport, "multiViewport");

  if (info.has(39)) {
    issues.push_back(json_string("Int8 capability requires VK_KHR_shader_8bit_storage/VK_KHR_shader_float16_int8"));
  }
  if (info.has(61)) {
    issues.push_back(json_string("subgroup (GroupNonUniform) capability; verify PhysicalDeviceSubgroupProperties"));
  }
  return json_array(issues.data(), issues.size());
}

std::string capabilities_json(const SpirvInfo& info) {
  std::vector<std::string> out;
  out.reserve(info.capabilities.size());
  for (uint32_t c : info.capabilities) {
    out.push_back(json_string(spirv_capability_name(c)));
  }
  return json_array(out.data(), out.size());
}

std::string extensions_json(const SpirvInfo& info) {
  std::vector<std::string> out;
  out.reserve(info.extensions.size());
  for (const auto& e : info.extensions) out.push_back(json_string(e));
  return json_array(out.data(), out.size());
}

std::string entry_points_json(const SpirvInfo& info) {
  std::vector<std::string> out;
  out.reserve(info.entry_points.size());
  for (const auto& ep : info.entry_points) {
    out.push_back("{\"name\":" + json_string(ep.name) + ",\"model\":" + json_string(ep.model_name) + "}");
  }
  return json_array(out.data(), out.size());
}

// ---------------------------------------------------------------------------
// M1 quirk helpers
// ---------------------------------------------------------------------------

template <typename T>
T* chain_find(void* head, VkStructureType type) {
  auto* node = static_cast<VkBaseOutStructure*>(head);
  while (node) {
    if (node->sType == type) return reinterpret_cast<T*>(node);
    node = node->pNext;
  }
  return nullptr;
}

std::mutex g_quirk_log_mutex;
bool g_limits_logged = false;
bool g_budget_logged = false;
bool g_bda_logged = false;

void log_limits_once(const std::vector<std::string>& changes) {
  if (changes.empty()) return;
  std::lock_guard<std::mutex> lock(g_quirk_log_mutex);
  if (g_limits_logged) return;
  g_limits_logged = true;

  std::vector<std::string> encoded;
  encoded.reserve(changes.size());
  for (const auto& change : changes) encoded.push_back(json_string(change));

  std::string fields;
  fields += "\"quirk\":\"clamp-limits\"";
  fields += ",\"changes\":" + json_array(encoded.data(), encoded.size());
  log_event("quirk", "apply", fields);
  for (const auto& change : changes) log_line('I', "QUIRK clamp-limits %s", change.c_str());
}

void log_budget_once(uint32_t heaps) {
  std::lock_guard<std::mutex> lock(g_quirk_log_mutex);
  if (g_budget_logged) return;
  g_budget_logged = true;
  std::string fields;
  fields += "\"quirk\":\"memory-budget\"";
  fields += ",\"extension\":" + json_string(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
  fields += ",\"heaps\":" + json_u32(heaps);
  log_event("quirk", "apply", fields);
  log_line('I', "QUIRK memory-budget synthesised for %u heaps", heaps);
}

void log_bda_once() {
  std::lock_guard<std::mutex> lock(g_quirk_log_mutex);
  if (g_bda_logged) return;
  g_bda_logged = true;
  log_event("quirk", "apply", "\"quirk\":\"mask-bda\"");
  log_line('I', "QUIRK mask-bda: reporting bufferDeviceAddress=false");
}

void fill_memory_budget(VkPhysicalDeviceMemoryProperties2* props) {
  if (!props) return;
  auto* budget = chain_find<VkPhysicalDeviceMemoryBudgetPropertiesEXT>(
      props->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT);
  if (!budget) return;

  const uint32_t heaps = props->memoryProperties.memoryHeapCount;
  for (uint32_t i = 0; i < VK_MAX_MEMORY_HEAPS; ++i) {
    if (i < heaps) {
      budget->heapBudget[i] = props->memoryProperties.memoryHeaps[i].size;
      budget->heapUsage[i] = 0;
    } else {
      budget->heapBudget[i] = 0;
      budget->heapUsage[i] = 0;
    }
  }
  log_budget_once(heaps);
}

// ---------------------------------------------------------------------------
// M2 helpers: surface format shaping and extension masking
// ---------------------------------------------------------------------------

std::mutex g_shape_log_mutex;
bool g_surface_format_logged = false;
bool g_mask_logged = false;

void log_surface_format_once(const Quirks& q, uint32_t before, uint32_t after, bool replaced) {
  std::lock_guard<std::mutex> lock(g_shape_log_mutex);
  if (g_surface_format_logged) return;
  g_surface_format_logged = true;

  std::string fields;
  fields += "\"quirk\":\"surface-format\"";
  fields += ",\"requested\":" + json_string(format_name(q.surface_format));
  fields += ",\"hideOthers\":" + json_bool(q.surface_format_hide);
  fields += ",\"reportedBefore\":" + json_u32(before);
  fields += ",\"reportedAfter\":" + json_u32(after);
  fields += ",\"replacedUndefined\":" + json_bool(replaced);
  log_event("quirk", "apply", fields);
  log_line('I', "QUIRK surface-format requested=%s hide=%d formats=%u->%u%s",
           format_name(q.surface_format).c_str(), q.surface_format_hide ? 1 : 0, before, after,
           replaced ? " (undefined sentinel replaced)" : "");
}

void log_mask_once(const Quirks& q, uint32_t before, uint32_t after) {
  std::lock_guard<std::mutex> lock(g_shape_log_mutex);
  if (g_mask_logged) return;
  g_mask_logged = true;

  std::vector<std::string> names;
  for (const auto& name : q.mask_extensions) names.push_back(json_string(name));
  std::string fields;
  fields += "\"quirk\":\"mask-extensions\"";
  fields += ",\"masked\":" + json_array(names.data(), names.size());
  fields += ",\"reportedBefore\":" + json_u32(before);
  fields += ",\"reportedAfter\":" + json_u32(after);
  log_event("quirk", "apply", fields);
  log_line('I', "QUIRK mask-extensions %zu names, device extensions %u->%u",
           q.mask_extensions.size(), before, after);
}

template <typename T, typename FmtOf, typename SetFmt>
void shape_surface_list(const Quirks& q, std::vector<T>& list, FmtOf fmt_of, SetFmt set_fmt) {
  if (list.empty() || !q.enabled || !q.surface_format_set) return;
  const uint32_t before = static_cast<uint32_t>(list.size());
  bool replaced = false;

  if (list.size() == 1 && fmt_of(list[0]) == VK_FORMAT_UNDEFINED) {
    // "Any format" sentinel: answer with the requested format instead.
    set_fmt(list[0], q.surface_format);
    replaced = true;
  } else {
    std::vector<T> kept;
    kept.reserve(list.size());
    for (const auto& entry : list) {
      if (surface_format_is_preferred(q, fmt_of(entry))) kept.push_back(entry);
    }
    if (!q.surface_format_hide) {
      for (const auto& entry : list) {
        if (!surface_format_is_preferred(q, fmt_of(entry))) kept.push_back(entry);
      }
    }
    if (kept.empty()) {
      // The requested format is not offered by the surface. Leave the driver's
      // list untouched rather than exposing a format the surface cannot use.
      return;
    }
    list.swap(kept);
  }
  log_surface_format_once(q, before, static_cast<uint32_t>(list.size()), replaced);
}

VkResult enumerate_masked_device_extensions(InstanceCtx* inst, VkPhysicalDevice physical,
                                            uint32_t* count, VkExtensionProperties* properties,
                                            const std::vector<VkExtensionProperties>& synthetic) {
  const Quirks& q = quirks();
  uint32_t driver_count = 0;
  VkResult result =
      inst->down.EnumerateDeviceExtensionProperties(physical, nullptr, &driver_count, nullptr);
  if (result != VK_SUCCESS) return result;

  std::vector<VkExtensionProperties> all(driver_count);
  if (driver_count) {
    uint32_t filled = driver_count;
    result = inst->down.EnumerateDeviceExtensionProperties(physical, nullptr, &filled, all.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) return result;
    all.resize(filled);
  }
  for (const auto& entry : synthetic) {
    bool present = false;
    for (const auto& existing : all) {
      if (!std::strcmp(existing.extensionName, entry.extensionName)) {
        present = true;
        break;
      }
    }
    if (!present) all.push_back(entry);
  }

  std::vector<VkExtensionProperties> kept;
  kept.reserve(all.size());
  for (const auto& entry : all) {
    if (!is_extension_masked(q, entry.extensionName)) kept.push_back(entry);
  }
  log_mask_once(q, static_cast<uint32_t>(all.size()), static_cast<uint32_t>(kept.size()));

  if (!properties) {
    *count = static_cast<uint32_t>(kept.size());
    return VK_SUCCESS;
  }
  const uint32_t capacity = *count;
  const uint32_t written =
      capacity < kept.size() ? capacity : static_cast<uint32_t>(kept.size());
  for (uint32_t i = 0; i < written; ++i) properties[i] = kept[i];
  *count = written;
  return written < kept.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

}  // namespace

void on_instance_created(InstanceCtx* inst) {
  if (!inst) return;
  log_line('I', "instance created proxy=%d icd=%d version=%s", inst->proxy ? 1 : 0,
           inst->icd ? 1 : 0, PVRMINE_VERSION);
}

void on_device_created(DeviceCtx* dev) {
  if (!dev) return;
  log_init(dev->proxy ? "proxy" : "layer");
  const Quirks& q = quirks();
  if (q.enabled) {
    std::string fields;
    fields += "\"clampLimits\":" + json_bool(q.clamp_limits);
    fields += ",\"memoryBudget\":" + json_bool(q.memory_budget);
    fields += ",\"maskBda\":" + json_bool(q.mask_bda);
    fields += ",\"presentModeSet\":" + json_bool(q.present_mode_set);
    fields += ",\"presentMode\":" + json_u32(static_cast<uint32_t>(q.present_mode));
    fields += ",\"surfaceFormatSet\":" + json_bool(q.surface_format_set);
    if (q.surface_format_set) {
      fields += ",\"surfaceFormat\":" + json_string(format_name(q.surface_format));
      fields += ",\"surfaceFormatHide\":" + json_bool(q.surface_format_hide);
    }
    fields += ",\"shaderSwizzleSet\":" + json_bool(q.shader_swizzle_set);
    if (q.shader_swizzle_set) {
      char swizzle[8] = {0};
      const char* names = "rgba10";
      for (int i = 0; i < 4; ++i) swizzle[i] = names[q.shader_swizzle[i] < 6 ? q.shader_swizzle[i] : 0];
      fields += ",\"shaderSwizzle\":" + json_string(swizzle);
      fields += ",\"shaderSwizzleAll\":" + json_bool(q.shader_swizzle_all);
      if (q.shader_swizzle_hash) {
        fields += ",\"shaderSwizzleHash\":" + json_string(hex64(q.shader_swizzle_hash));
      }
    }
    fields += ",\"maskExtensions\":" + json_u32(static_cast<uint32_t>(q.mask_extensions.size()));
    fields += ",\"dumpFrame\":" + json_u32(q.dump_frame);
    std::string dump_frames;
    for (size_t i = 0; i < q.dump_frames.size(); ++i) {
      if (i) dump_frames += ",";
      dump_frames += json_u32(q.dump_frames[i]);
    }
    fields += ",\"dumpFrames\":[" + dump_frames + "]";
    fields += ",\"logPipelines\":" + json_bool(q.log_pipelines);
    fields += ",\"logDraws\":" + json_bool(q.log_draws);
    fields += ",\"logViews\":" + json_bool(q.log_views);
    fields += ",\"logBindings\":" + json_bool(q.log_bindings);
    fields += ",\"maskFeatures\":" + json_u32(static_cast<uint32_t>(q.mask_features.size()));
    fields += ",\"forceCullNone\":" + json_bool(q.force_cull_none);
    fields += ",\"forceWireframe\":" + json_bool(q.force_wireframe);
    fields += ",\"forceOpaque\":" + json_bool(q.force_opaque);
    fields += ",\"forceNoStencil\":" + json_bool(q.force_no_stencil);
    fields += ",\"forceDepthAlways\":" + json_bool(q.force_depth_always);
    fields += ",\"logDescriptors\":" + json_bool(q.log_descriptors);
    fields += ",\"logIndirectArgs\":" + json_bool(q.log_indirect_args);
    fields += ",\"forceFrontFace\":" + json_u32(static_cast<uint32_t>(q.force_front_face));
    log_event("quirk", "config", fields);
    log_line('I', "QUIRK config clamp=%d budget=%d maskBda=%d presentMode=%d/%u "
                   "surfaceFormat=%d/%s hide=%d swizzle=%d all=%d maskExt=%zu dumpFrame=%u",
             q.clamp_limits ? 1 : 0, q.memory_budget ? 1 : 0, q.mask_bda ? 1 : 0,
             q.present_mode_set ? 1 : 0, static_cast<unsigned>(q.present_mode),
             q.surface_format_set ? 1 : 0,
             q.surface_format_set ? format_name(q.surface_format).c_str() : "-",
             q.surface_format_hide ? 1 : 0, q.shader_swizzle_set ? 1 : 0,
             q.shader_swizzle_all ? 1 : 0, q.mask_extensions.size(), q.dump_frame);
  }
  capture_baseline(dev);
}

void hook_get_physical_device_properties(InstanceCtx* inst, VkPhysicalDevice physical,
                                         VkPhysicalDeviceProperties* props) {
  if (!inst || !inst->down.GetPhysicalDeviceProperties) return;
  inst->down.GetPhysicalDeviceProperties(physical, props);
  if (!props) return;

  const Quirks& q = quirks();
  if (!q.enabled || !q.clamp_limits) return;

  std::vector<std::string> changes;
  clamp_device_limits(props->limits, &changes);
  log_limits_once(changes);
}

void hook_get_physical_device_properties2(InstanceCtx* inst, VkPhysicalDevice physical,
                                          VkPhysicalDeviceProperties2* props) {
  if (!inst || !inst->down.GetPhysicalDeviceProperties2) return;
  inst->down.GetPhysicalDeviceProperties2(physical, props);
  if (!props) return;

  const Quirks& q = quirks();
  if (!q.enabled || !q.clamp_limits) return;

  std::vector<std::string> changes;
  clamp_device_limits(props->properties.limits, &changes);

  if (auto* maintenance = chain_find<VkPhysicalDeviceMaintenance3Properties>(
          props->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES)) {
    clamp_maintenance3(*maintenance, &changes);
  }
  log_limits_once(changes);
}

void hook_get_physical_device_features2(InstanceCtx* inst, VkPhysicalDevice physical,
                                        VkPhysicalDeviceFeatures2* features) {
  if (!inst || !inst->down.GetPhysicalDeviceFeatures2) return;
  inst->down.GetPhysicalDeviceFeatures2(physical, features);
  if (!features) return;

  const Quirks& q = quirks();
  if (!q.enabled) return;
  if (!q.mask_bda && q.mask_features.empty()) return;

  bool masked = false;
  if (q.mask_bda) {
    if (auto* vulkan12 = chain_find<VkPhysicalDeviceVulkan12Features>(
            features->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)) {
      if (vulkan12->bufferDeviceAddress) {
        vulkan12->bufferDeviceAddress = VK_FALSE;
        masked = true;
      }
    }
    if (auto* bda = chain_find<VkPhysicalDeviceBufferDeviceAddressFeatures>(
            features->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES)) {
      if (bda->bufferDeviceAddress) {
        bda->bufferDeviceAddress = VK_FALSE;
        masked = true;
      }
    }
    if (masked) log_bda_once();
  }

  // M3: hide named feature bits by Vulkan field name. DXVK selects different
  // shader variants based on these, so masking one forces a fallback path
  // (for example without per-draw parameters or clip/cull distance).
  uint32_t feature_changes = 0;
  auto clear_if_masked = [&](VkBool32& field, const char* name) {
    if (field && is_feature_masked(q, name)) {
      field = VK_FALSE;
      ++feature_changes;
    }
  };
  if (!q.mask_features.empty()) {
    clear_if_masked(features->features.shaderClipDistance, "shaderClipDistance");
    clear_if_masked(features->features.shaderCullDistance, "shaderCullDistance");
    clear_if_masked(features->features.shaderInt64, "shaderInt64");
    clear_if_masked(features->features.geometryShader, "geometryShader");
    clear_if_masked(features->features.tessellationShader, "tessellationShader");
    if (auto* v11 = chain_find<VkPhysicalDeviceVulkan11Features>(
            features->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES)) {
      clear_if_masked(v11->shaderDrawParameters, "shaderDrawParameters");
      clear_if_masked(v11->samplerYcbcrConversion, "samplerYcbcrConversion");
      clear_if_masked(v11->multiview, "multiview");
    }
    if (auto* sdp = chain_find<VkPhysicalDeviceShaderDrawParametersFeatures>(
            features->pNext,
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES)) {
      clear_if_masked(sdp->shaderDrawParameters, "shaderDrawParameters");
    }
    if (auto* v12 = chain_find<VkPhysicalDeviceVulkan12Features>(
            features->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)) {
      clear_if_masked(v12->runtimeDescriptorArray, "runtimeDescriptorArray");
      clear_if_masked(v12->drawIndirectCount, "drawIndirectCount");
      clear_if_masked(v12->shaderFloat16, "shaderFloat16");
    }
  }
  if (feature_changes) {
    std::vector<std::string> names;
    for (const auto& n : q.mask_features) names.push_back(json_string(n));
    std::string fields;
    fields += "\"quirk\":\"mask-features\"";
    fields += ",\"masked\":" + json_array(names.data(), names.size());
    fields += ",\"changes\":" + json_u32(feature_changes);
    log_event("quirk", "apply", fields);
    log_line('W', "QUIRK mask-features applied (%u fields cleared)", feature_changes);
  }
}

void hook_get_physical_device_memory_properties2(InstanceCtx* inst, VkPhysicalDevice physical,
                                                 VkPhysicalDeviceMemoryProperties2* props) {
  if (!inst || !inst->down.GetPhysicalDeviceMemoryProperties2) return;
  inst->down.GetPhysicalDeviceMemoryProperties2(physical, props);
  if (!props) return;

  const Quirks& q = quirks();
  if (!q.enabled || !q.memory_budget) return;

  fill_memory_budget(props);
}

VkResult hook_enumerate_device_extension_properties(InstanceCtx* inst, VkPhysicalDevice physical,
                                                    const char* layer_name, uint32_t* count,
                                                    VkExtensionProperties* properties) {
  if (!inst || !inst->down.EnumerateDeviceExtensionProperties) {
    return VK_ERROR_EXTENSION_NOT_PRESENT;
  }
  const auto synthetic_all = synthetic_device_extensions();
  std::vector<VkExtensionProperties> synthetic;
  synthetic.reserve(synthetic_all.size());
  for (const auto& entry : synthetic_all) {
    if (!is_extension_masked(quirks(), entry.extensionName)) synthetic.push_back(entry);
  }
  if (!count) {
    return inst->down.EnumerateDeviceExtensionProperties(physical, layer_name, count, properties);
  }

  if (layer_name == nullptr && quirks().enabled && !quirks().mask_extensions.empty()) {
    return enumerate_masked_device_extensions(inst, physical, count, properties, synthetic);
  }

  // The loader asks each layer for its own contributed extensions by passing
  // that layer's name. Answer that query locally; do not forward our name to
  // the ICD. A query for another layer is passed through untouched.
  if (layer_name != nullptr) {
    if (std::strcmp(layer_name, kLayerName) != 0) {
      return inst->down.EnumerateDeviceExtensionProperties(physical, layer_name, count, properties);
    }
    if (synthetic.empty()) {
      *count = 0;
      return VK_SUCCESS;
    }
    if (!properties) {
      *count = static_cast<uint32_t>(synthetic.size());
      return VK_SUCCESS;
    }
    const uint32_t capacity = *count;
    const uint32_t written = capacity < synthetic.size() ? capacity
                                                         : static_cast<uint32_t>(synthetic.size());
    for (uint32_t i = 0; i < written; ++i) properties[i] = synthetic[i];
    *count = written;
    return written < synthetic.size() ? VK_INCOMPLETE : VK_SUCCESS;
  }

  if (synthetic.empty()) {
    return inst->down.EnumerateDeviceExtensionProperties(physical, layer_name, count, properties);
  }

  if (!properties) {
    uint32_t driver_count = 0;
    const VkResult result =
        inst->down.EnumerateDeviceExtensionProperties(physical, layer_name, &driver_count, nullptr);
    if (result != VK_SUCCESS) return result;
    *count = driver_count + static_cast<uint32_t>(synthetic.size());
    return VK_SUCCESS;
  }

  const uint32_t capacity = *count;
  uint32_t written = capacity;
  const VkResult result =
      inst->down.EnumerateDeviceExtensionProperties(physical, layer_name, &written, properties);
  if (result != VK_SUCCESS) {
    *count = written;
    return result;
  }

  // Never advertise an extension twice if a future driver starts exposing it.
  uint32_t add = 0;
  for (const auto& entry : synthetic) {
    bool present = false;
    for (uint32_t i = 0; i < written; ++i) {
      if (!std::strcmp(properties[i].extensionName, entry.extensionName)) {
        present = true;
        break;
      }
    }
    if (present) continue;
    if (written + add >= capacity) break;
    properties[written + add] = entry;
    ++add;
  }
  *count = written + add;
  return add < synthetic.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult hook_get_physical_device_surface_formats(InstanceCtx* inst, VkPhysicalDevice physical,
                                                  VkSurfaceKHR surface, uint32_t* count,
                                                  VkSurfaceFormatKHR* formats) {
  if (!inst || !inst->down.GetPhysicalDeviceSurfaceFormatsKHR) {
    return VK_ERROR_EXTENSION_NOT_PRESENT;
  }
  VkResult result =
      inst->down.GetPhysicalDeviceSurfaceFormatsKHR(physical, surface, count, formats);
  const Quirks& q = quirks();
  if (!q.enabled || !q.surface_format_set || !count) return result;
  if (result != VK_SUCCESS && result != VK_INCOMPLETE) return result;

  // Query-only pass: report the shrunken count so the application allocates a
  // list big enough for the filtered result.
  if (!formats) {
    uint32_t driver_count = 0;
    VkResult probe =
        inst->down.GetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &driver_count, nullptr);
    if (probe != VK_SUCCESS) return probe;
    std::vector<VkSurfaceFormatKHR> all(driver_count);
    uint32_t filled = driver_count;
    if (driver_count) {
      probe = inst->down.GetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &filled, all.data());
      if (probe != VK_SUCCESS && probe != VK_INCOMPLETE) return probe;
      all.resize(filled);
    }
    shape_surface_list(q, all,
                       [](const VkSurfaceFormatKHR& f) { return f.format; },
                       [](VkSurfaceFormatKHR& f, VkFormat v) { f.format = v; });
    *count = static_cast<uint32_t>(all.size());
    return VK_SUCCESS;
  }

  std::vector<VkSurfaceFormatKHR> all(formats, formats + *count);
  shape_surface_list(q, all,
                     [](const VkSurfaceFormatKHR& f) { return f.format; },
                     [](VkSurfaceFormatKHR& f, VkFormat v) { f.format = v; });
  const uint32_t capacity = *count;
  const uint32_t written = capacity < all.size() ? capacity : static_cast<uint32_t>(all.size());
  for (uint32_t i = 0; i < written; ++i) formats[i] = all[i];
  *count = written;
  return written < all.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult hook_get_physical_device_surface_formats2(InstanceCtx* inst, VkPhysicalDevice physical,
                                                   const VkPhysicalDeviceSurfaceInfo2KHR* info,
                                                   uint32_t* count,
                                                   VkSurfaceFormat2KHR* formats) {
  if (!inst || !inst->down.GetPhysicalDeviceSurfaceFormats2KHR) {
    return VK_ERROR_EXTENSION_NOT_PRESENT;
  }
  VkResult result =
      inst->down.GetPhysicalDeviceSurfaceFormats2KHR(physical, info, count, formats);
  const Quirks& q = quirks();
  if (!q.enabled || !q.surface_format_set || !count) return result;
  if (result != VK_SUCCESS && result != VK_INCOMPLETE) return result;

  if (!formats) {
    uint32_t driver_count = 0;
    VkResult probe =
        inst->down.GetPhysicalDeviceSurfaceFormats2KHR(physical, info, &driver_count, nullptr);
    if (probe != VK_SUCCESS) return probe;
    std::vector<VkSurfaceFormat2KHR> all(driver_count);
    uint32_t filled = driver_count;
    if (driver_count) {
      probe = inst->down.GetPhysicalDeviceSurfaceFormats2KHR(physical, info, &filled, all.data());
      if (probe != VK_SUCCESS && probe != VK_INCOMPLETE) return probe;
      all.resize(filled);
    }
    shape_surface_list(q, all,
                       [](const VkSurfaceFormat2KHR& f) { return f.surfaceFormat.format; },
                       [](VkSurfaceFormat2KHR& f, VkFormat v) { f.surfaceFormat.format = v; });
    *count = static_cast<uint32_t>(all.size());
    return VK_SUCCESS;
  }

  std::vector<VkSurfaceFormat2KHR> all(formats, formats + *count);
  shape_surface_list(q, all,
                     [](const VkSurfaceFormat2KHR& f) { return f.surfaceFormat.format; },
                     [](VkSurfaceFormat2KHR& f, VkFormat v) { f.surfaceFormat.format = v; });
  const uint32_t capacity = *count;
  const uint32_t written = capacity < all.size() ? capacity : static_cast<uint32_t>(all.size());
  for (uint32_t i = 0; i < written; ++i) formats[i] = all[i];
  *count = written;
  return written < all.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult hook_create_image(DeviceCtx* dev, const VkImageCreateInfo* ci,
                           const VkAllocationCallbacks* allocator, VkImage* image) {
  if (!dev || !ci || !dev->down.CreateImage) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.CreateImage(dev->device, ci, allocator, image);
  dev->images.fetch_add(1, std::memory_order_relaxed);
  if (result == VK_SUCCESS && image && *image && ci) {
    std::lock_guard<std::mutex> lock(g_image_mutex);
    g_image_formats[*image] = ci->format;
  }

  if (!log_enabled() || !json_bool_env("PVRMINE_LOG_IMAGES", true)) return result;

  VkImageFormatProperties props{};
  const VkResult support = query_image_support(dev, ci, &props);

  std::string fields;
  fields += "\"format\":" + json_string(format_name(ci->format));
  fields += ",\"imageType\":" + json_string(image_type_name(ci->imageType));
  fields += ",\"extent\":" + extent_array(ci->extent);
  fields += ",\"mipLevels\":" + json_u32(ci->mipLevels);
  fields += ",\"arrayLayers\":" + json_u32(ci->arrayLayers);
  fields += ",\"samples\":" + json_string(sample_count_name(ci->samples));
  fields += ",\"tiling\":" + json_string(tiling_name(ci->tiling));
  fields += ",\"usage\":" + image_usage_array(ci->usage);
  fields += ",\"flags\":" + image_create_flags_array(ci->flags);
  fields += ",\"sharingMode\":" + json_string(sharing_mode_name(ci->sharingMode));
  fields += ",\"initialLayout\":" + json_u32(static_cast<uint32_t>(ci->initialLayout));
  fields += ",\"result\":" + json_string(result_name(result));
  fields += ",\"supportQuery\":" + json_string(result_name(support));
  fields += ",\"supported\":" + json_bool(support == VK_SUCCESS);
  if (support == VK_SUCCESS) {
    fields += ",\"sampleCounts\":" + json_u32(props.sampleCounts);
    fields += ",\"maxExtent\":" + extent_array(props.maxExtent);
    fields += ",\"maxResourceSize\":" + json_u64(props.maxResourceSize);
  }

  log_event("image", support == VK_SUCCESS ? "create" : "unsupported-query", fields);
  if (support != VK_SUCCESS) {
    log_line('W', "IMAGE unsupported query format=%s usage=0x%x type=%s tiling=%s query=%s result=%s",
             format_name(ci->format).c_str(), ci->usage, image_type_name(ci->imageType).c_str(),
             tiling_name(ci->tiling).c_str(), result_name(support).c_str(), result_name(result).c_str());
  }
  return result;
}

void hook_destroy_image(DeviceCtx* dev, VkImage image, const VkAllocationCallbacks* allocator) {
  {
    std::lock_guard<std::mutex> lock(g_image_mutex);
    g_image_formats.erase(image);
  }
  if (dev && dev->down.DestroyImage) dev->down.DestroyImage(dev->device, image, allocator);
}

VkResult hook_create_shader_module(DeviceCtx* dev, const VkShaderModuleCreateInfo* ci,
                                   const VkAllocationCallbacks* allocator, VkShaderModule* module) {
  if (!dev || !ci || !dev->down.CreateShaderModule) return VK_ERROR_INITIALIZATION_FAILED;

  const Quirks& q = quirks();
  const VkShaderModuleCreateInfo* effective = ci;
  VkShaderModuleCreateInfo patched{};
  SpirvSwizzleResult swizzle;
  uint64_t shader_hash = 0;

  if (q.enabled && q.shader_swizzle_set && ci->pCode && ci->codeSize >= 5 * sizeof(uint32_t)) {
    shader_hash = fnv1a(ci->pCode, ci->codeSize);
    const bool hash_match =
        q.shader_swizzle_hash != 0 ? shader_hash == q.shader_swizzle_hash : true;
    if (hash_match) {
      const bool require_present = q.shader_swizzle_hash == 0 && !q.shader_swizzle_all;
      swizzle = spirv_swizzle_fragment_output(ci->pCode, ci->codeSize, q.shader_swizzle,
                                              require_present);
      if (swizzle.changed) {
        patched = *ci;
        patched.pCode = swizzle.code.data();
        patched.codeSize = swizzle.code.size() * sizeof(uint32_t);
        effective = &patched;

        std::string fields;
        fields += "\"hash\":" + json_string(hex64(shader_hash));
        fields += ",\"presentLike\":" + json_bool(swizzle.present_like);
        fields += ",\"codeSizeBefore\":" + json_u64(ci->codeSize);
        fields += ",\"codeSizeAfter\":" + json_u64(patched.codeSize);
        log_event("quirk", "shader-swizzle", fields);
        log_line('W', "QUIRK shader-swizzle hash=%s presentLike=%d size=%zu->%zu",
                 hex64(shader_hash).c_str(), swizzle.present_like ? 1 : 0,
                 static_cast<size_t>(ci->codeSize), swizzle.code.size() * sizeof(uint32_t));
      }
    }
  }

  const VkResult result = dev->down.CreateShaderModule(dev->device, effective, allocator, module);
  dev->shaders.fetch_add(1, std::memory_order_relaxed);

  // M3: remember module -> hash for pipeline stage attribution. This must
  // happen even when shader logging is off or the module was already seen.
  if (result == VK_SUCCESS && module && *module && q.enabled && ci->pCode) {
    const uint64_t module_hash = fnv1a(ci->pCode, ci->codeSize);
    std::lock_guard<std::mutex> lock(g_module_mutex);
    g_modules[*module] = module_hash;
  }

  if (!log_enabled() || !json_bool_env("PVRMINE_LOG_SHADERS", true)) return result;
  if (!ci->pCode || ci->codeSize < 5 * sizeof(uint32_t)) return result;

  SpirvInfo info;
  const bool parsed = spirv_analyze(ci->pCode, ci->codeSize, info);
  const uint64_t hash = fnv1a(ci->pCode, ci->codeSize);

  bool first = false;
  {
    std::lock_guard<std::mutex> lock(g_shader_mutex);
    first = g_seen_shaders.insert(hash).second;
  }
  if (!first) return result;

  std::string spv_path;
  const std::string dir = log_dir();
  if (parsed && !dir.empty()) {
    const std::string spv_dir = dir + "/spv";
    ensure_dir(spv_dir);
    spv_path = spv_dir + "/" + hex64(hash) + ".spv";
    if (!write_file(spv_path, ci->pCode, ci->codeSize)) spv_path = "(write failed)";
  }

  std::string fields;
  fields += "\"hash\":" + json_string(hex64(hash));
  fields += ",\"codeSize\":" + json_u64(ci->codeSize);
  fields += ",\"result\":" + json_string(result_name(result));
  fields += ",\"parsed\":" + json_bool(parsed);
  if (parsed) {
    fields += ",\"spirvVersion\":" + json_string(spirv_version_string(info.version));
    fields += ",\"generator\":\"0x" + hex64(info.generator).substr(2) + "\"";
    fields += ",\"bound\":" + json_u32(info.bound);
    fields += ",\"capabilities\":" + capabilities_json(info);
    fields += ",\"extensions\":" + extensions_json(info);
    fields += ",\"entryPoints\":" + entry_points_json(info);
    fields += ",\"issues\":" + shader_issues(info, dev);
  } else {
    fields += ",\"parseError\":" + json_string(info.parse_error);
  }
  fields += ",\"spv\":" + json_string(spv_path);

  log_event("shader", "create", fields);

  if (!parsed) {
    log_line('W', "SHADER unparsed hash=%s error=%s", hex64(hash).c_str(), info.parse_error.c_str());
  } else {
    log_line('I', "SHADER hash=%s ver=%s caps=%zu entries=%zu spv=%s", hex64(hash).c_str(),
             spirv_version_string(info.version).c_str(), info.capabilities.size(),
             info.entry_points.size(), spv_path.c_str());
    for (const auto& ep : info.entry_points) {
      log_line('I', "SHADER entry name=%s model=%s", ep.name.c_str(), ep.model_name.c_str());
    }
  }
  return result;
}

void hook_destroy_shader_module(DeviceCtx* dev, VkShaderModule module,
                                const VkAllocationCallbacks* allocator) {
  {
    std::lock_guard<std::mutex> lock(g_module_mutex);
    g_modules.erase(module);
  }
  if (dev && dev->down.DestroyShaderModule) {
    dev->down.DestroyShaderModule(dev->device, module, allocator);
  }
}

// ---------------------------------------------------------------------------
// M3 pipeline/draw instrumentation
// ---------------------------------------------------------------------------

namespace {

std::string stages_json(const uint64_t hashes[6]) {
  const char* names[6] = {"vertex", "tessellationControl", "tessellationEvaluation",
                          "geometry", "fragment", "compute"};
  std::string out;
  bool first = true;
  for (int i = 0; i < 6; ++i) {
    if (!hashes[i]) continue;
    if (!first) out += ",";
    first = false;
    out += "\"";
    out += names[i];
    out += "\":";
    out += json_string(hex64(hashes[i]));
  }
  return out;
}

std::string stencil_op_fields(const VkStencilOpState& s, const char* prefix) {
  std::string fields;
  fields += ",\"";
  fields += prefix;
  fields += "FailOp\":" + json_u32(static_cast<uint32_t>(s.failOp));
  fields += ",\"";
  fields += prefix;
  fields += "PassOp\":" + json_u32(static_cast<uint32_t>(s.passOp));
  fields += ",\"";
  fields += prefix;
  fields += "DepthFailOp\":" + json_u32(static_cast<uint32_t>(s.depthFailOp));
  fields += ",\"";
  fields += prefix;
  fields += "CompareOp\":" + json_u32(static_cast<uint32_t>(s.compareOp));
  fields += ",\"";
  fields += prefix;
  fields += "CompareMask\":" + json_u32(s.compareMask);
  fields += ",\"";
  fields += prefix;
  fields += "WriteMask\":" + json_u32(s.writeMask);
  fields += ",\"";
  fields += prefix;
  fields += "Reference\":" + json_u32(s.reference);
  return fields;
}

std::string pipeline_state_fields(const VkGraphicsPipelineCreateInfo* ci, bool patched) {
  if (!ci) return "";
  std::string fields;
  const VkPipelineInputAssemblyStateCreateInfo* ia = ci->pInputAssemblyState;
  const VkPipelineRasterizationStateCreateInfo* rs = ci->pRasterizationState;
  const VkPipelineMultisampleStateCreateInfo* ms = ci->pMultisampleState;
  const VkPipelineDepthStencilStateCreateInfo* ds = ci->pDepthStencilState;
  const VkPipelineColorBlendStateCreateInfo* cb = ci->pColorBlendState;

  fields += ",\"patched\":" + json_bool(patched);
  fields += ",\"renderPass\":" + json_string(hex64(static_cast<uint64_t>(
                reinterpret_cast<uintptr_t>(ci->renderPass))));
  if (const auto* rendering = chain_find<VkPipelineRenderingCreateInfo>(
          const_cast<void*>(ci->pNext), VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO)) {
    fields += ",\"dynamicRendering\":true";
    std::string colors;
    for (uint32_t i = 0; i < rendering->colorAttachmentCount; ++i) {
      if (i) colors += ",";
      colors += json_string(format_name(rendering->pColorAttachmentFormats[i]));
    }
    fields += ",\"renderingColorFormats\":[" + colors + "]";
    fields += ",\"renderingDepthFormat\":" +
              json_string(format_name(rendering->depthAttachmentFormat));
    fields += ",\"renderingStencilFormat\":" +
              json_string(format_name(rendering->stencilAttachmentFormat));
  }

  fields += ",\"topology\":" +
            json_u32(static_cast<uint32_t>(ia ? ia->topology : VK_PRIMITIVE_TOPOLOGY_MAX_ENUM));
  if (ia) fields += ",\"primitiveRestart\":" + json_bool(ia->primitiveRestartEnable != 0);
  if (rs) {
    fields += ",\"polygonMode\":" + json_u32(static_cast<uint32_t>(rs->polygonMode));
    fields += ",\"cullMode\":" + json_u32(static_cast<uint32_t>(rs->cullMode));
    fields += ",\"frontFace\":" + json_u32(static_cast<uint32_t>(rs->frontFace));
    fields += ",\"depthClamp\":" + json_bool(rs->depthClampEnable != 0);
    fields += ",\"rasterizerDiscard\":" + json_bool(rs->rasterizerDiscardEnable != 0);
  }
  if (ms) {
    fields += ",\"samples\":" + json_u32(static_cast<uint32_t>(ms->rasterizationSamples));
    fields += ",\"sampleShading\":" + json_bool(ms->sampleShadingEnable != 0);
    fields += ",\"alphaToCoverage\":" + json_bool(ms->alphaToCoverageEnable != 0);
    fields += ",\"alphaToOne\":" + json_bool(ms->alphaToOneEnable != 0);
  }
  if (ds) {
    fields += ",\"depthTest\":" + json_bool(ds->depthTestEnable != 0);
    fields += ",\"depthWrite\":" + json_bool(ds->depthWriteEnable != 0);
    fields += ",\"depthCompareOp\":" + json_u32(static_cast<uint32_t>(ds->depthCompareOp));
    fields += ",\"stencilTest\":" + json_bool(ds->stencilTestEnable != 0);
    fields += ",\"depthBoundsTest\":" + json_bool(ds->depthBoundsTestEnable != 0);
    fields += ",\"minDepthBounds\":" + json_double(ds->minDepthBounds);
    fields += ",\"maxDepthBounds\":" + json_double(ds->maxDepthBounds);
    fields += stencil_op_fields(ds->front, "stencilFront");
    fields += stencil_op_fields(ds->back, "stencilBack");
  }
  if (cb) {
    std::string blend;
    std::string masks;
    for (uint32_t i = 0; i < cb->attachmentCount; ++i) {
      if (i) {
        blend += ",";
        masks += ",";
      }
      blend += json_bool(cb->pAttachments[i].blendEnable != 0);
      masks += json_u32(cb->pAttachments[i].colorWriteMask);
    }
    fields += ",\"colorAttachments\":" + json_u32(cb->attachmentCount);
    fields += ",\"logicOp\":" + json_bool(cb->logicOpEnable != 0);
    fields += ",\"blendAttachments\":[" + blend + "]";
    fields += ",\"colorWriteMasks\":[" + masks + "]";
    if (cb->attachmentCount > 0) {
      const VkPipelineColorBlendAttachmentState& a = cb->pAttachments[0];
      fields += ",\"srcColorBlend\":" + json_u32(static_cast<uint32_t>(a.srcColorBlendFactor));
      fields += ",\"dstColorBlend\":" + json_u32(static_cast<uint32_t>(a.dstColorBlendFactor));
      fields += ",\"colorBlendOp\":" + json_u32(static_cast<uint32_t>(a.colorBlendOp));
      fields += ",\"srcAlphaBlend\":" + json_u32(static_cast<uint32_t>(a.srcAlphaBlendFactor));
      fields += ",\"dstAlphaBlend\":" + json_u32(static_cast<uint32_t>(a.dstAlphaBlendFactor));
      fields += ",\"alphaBlendOp\":" + json_u32(static_cast<uint32_t>(a.alphaBlendOp));
    }
  }
  const VkPipelineVertexInputStateCreateInfo* vi = ci->pVertexInputState;
  if (vi) {
    fields += ",\"vertexBindings\":" + json_u32(vi->vertexBindingDescriptionCount);
    fields += ",\"vertexAttributes\":" + json_u32(vi->vertexAttributeDescriptionCount);
    std::string bindings;
    for (uint32_t i = 0; i < vi->vertexBindingDescriptionCount && i < 8; ++i) {
      if (i) bindings += ",";
      const VkVertexInputBindingDescription& b = vi->pVertexBindingDescriptions[i];
      bindings += "{\"binding\":" + json_u32(b.binding);
      bindings += ",\"stride\":" + json_u32(b.stride);
      bindings += ",\"rate\":" + json_u32(static_cast<uint32_t>(b.inputRate)) + "}";
    }
    fields += ",\"vertexBindingInfo\":[" + bindings + "]";
    std::string attributes;
    for (uint32_t i = 0; i < vi->vertexAttributeDescriptionCount && i < 16; ++i) {
      if (i) attributes += ",";
      const VkVertexInputAttributeDescription& a = vi->pVertexAttributeDescriptions[i];
      attributes += "{\"location\":" + json_u32(a.location);
      attributes += ",\"binding\":" + json_u32(a.binding);
      attributes += ",\"format\":" + json_string(format_name(a.format));
      attributes += ",\"offset\":" + json_u32(a.offset) + "}";
    }
    fields += ",\"vertexAttributeInfo\":[" + attributes + "]";
  }
  const VkPipelineDynamicStateCreateInfo* dyn = ci->pDynamicState;
  if (dyn) {
    std::string states;
    for (uint32_t i = 0; i < dyn->dynamicStateCount && i < 32; ++i) {
      if (i) states += ",";
      states += json_u32(static_cast<uint32_t>(dyn->pDynamicStates[i]));
    }
    fields += ",\"dynamicStates\":[" + states + "]";
  }
  fields += ",\"subpass\":" + json_u32(ci->subpass);
  return fields;
}

void log_pipeline_created(const Quirks& q, VkPipeline pipeline, VkPipelineBindPoint bind_point,
                          const uint64_t hashes[6], bool success, const char* state_fields) {
  if (!q.enabled || !q.log_pipelines || !log_enabled()) return;
  std::string fields;
  fields += "\"pipeline\":" +
            json_string(hex64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(pipeline))));
  fields += ",\"bindPoint\":" +
            json_string(bind_point == VK_PIPELINE_BIND_POINT_COMPUTE ? "COMPUTE" : "GRAPHICS");
  fields += ",\"stages\":{" + stages_json(hashes) + "}";
  fields += ",\"result\":" + json_string(success ? "SUCCESS" : "FAILED");
  if (state_fields) fields += state_fields;
  log_event("pipeline", "create", fields);
}

void record_pipeline(VkPipeline pipeline, VkPipelineBindPoint bind_point,
                     const VkPipelineShaderStageCreateInfo* stages, uint32_t stage_count,
                     bool success, const char* state_fields = nullptr) {
  uint64_t hashes[6] = {0, 0, 0, 0, 0, 0};
  if (stages) {
    for (uint32_t i = 0; i < stage_count; ++i) {
      const int slot = stage_slot(static_cast<VkShaderStageFlagBits>(stages[i].stage));
      if (slot >= 0) hashes[slot] = module_hash_of(stages[i].module);
    }
  }
  log_pipeline_created(quirks(), pipeline, bind_point, hashes, success, state_fields);
  if (!success || !pipeline) return;
  std::lock_guard<std::mutex> lock(g_pipeline_mutex);
  auto it = g_pipelines.find(pipeline);
  if (it == g_pipelines.end()) it = g_pipelines.try_emplace(pipeline).first;
  it->second.bind_point = bind_point;
  for (int i = 0; i < 6; ++i) it->second.stage_hash[i] = hashes[i];
}

bool buffer_binding_of(VkBuffer buffer, BufferBinding* out) {
  if (!buffer) return false;
  std::lock_guard<std::mutex> lock(g_buffer_mutex);
  const auto it = g_buffers.find(buffer);
  if (it == g_buffers.end()) return false;
  *out = it->second;
  return true;
}

bool read_host_memory(DeviceCtx* dev, VkDeviceMemory memory, VkDeviceSize offset, void* out,
                      size_t bytes) {
  if (!memory || !out || bytes == 0) return false;
  // Fast/safe path: the application already mapped this memory. Never touch the
  // mapping state, just read through the pointer it owns.
  {
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    const auto it = g_mapped_ranges.find(memory);
    if (it != g_mapped_ranges.end() && it->second.ptr) {
      const MappedRange& range = it->second;
      if (offset >= range.offset && offset + bytes <= range.offset + range.size) {
        std::memcpy(out, static_cast<const uint8_t*>(range.ptr) + (offset - range.offset),
                    bytes);
        return true;
      }
      return false;
    }
  }
  if (!dev || !dev->down.MapMemory || !dev->down.UnmapMemory) return false;
  void* mapped = nullptr;
  if (dev->down.MapMemory(dev->device, memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS ||
      !mapped) {
    return false;
  }
  std::memcpy(out, static_cast<const uint8_t*>(mapped) + offset, bytes);
  dev->down.UnmapMemory(dev->device, memory);
  return true;
}

// Reads the GPU-side indirect arguments when the buffer lives in host-visible
// coherent memory. DXVK uploads indirect parameters through staging buffers on
// many drivers, so an unknown result is itself useful evidence.
void note_indirect_args(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset,
                        bool indexed, uint32_t draw_count, uint32_t stride, VkBuffer count_buffer,
                        VkDeviceSize count_buffer_offset, uint32_t max_draw_count) {
  const Quirks& q = quirks();
  if (!q.enabled || !q.log_indirect_args || !dev) return;
  CmdState state = cmd_snapshot(cmd);
  if (!state.graphics) return;

  uint32_t probes = 0;
  {
    std::lock_guard<std::mutex> lock(g_pipeline_mutex);
    const auto it = g_pipelines.find(state.graphics);
    if (it == g_pipelines.end()) return;
    probes = it->second.indirect_probes;
  }

  BufferBinding binding;
  const bool binding_known = buffer_binding_of(buffer, &binding);
  const bool readable = binding_known && binding.host_visible && binding.host_coherent &&
                        binding.memory != VK_NULL_HANDLE;
  const uint32_t args_stride = stride ? stride : (indexed ? 20u : 16u);
  const uint32_t args_size = indexed ? 20u : 16u;
  const uint32_t sample_count = draw_count == 0 ? 1 : (draw_count < 2 ? draw_count : 2);

  uint32_t count_value = 0;
  bool count_known = false;
  BufferBinding count_binding;
  if (count_buffer && buffer_binding_of(count_buffer, &count_binding) &&
      count_binding.host_visible && count_binding.host_coherent &&
      count_binding.memory != VK_NULL_HANDLE &&
      count_buffer_offset + 4 <= count_binding.size) {
    uint32_t raw = 0;
    if (read_host_memory(dev, count_binding.memory,
                         static_cast<VkDeviceSize>(count_binding.offset) +
                             static_cast<VkDeviceSize>(count_buffer_offset),
                         &raw, sizeof(raw))) {
      count_value = raw;
      count_known = true;
    }
  }

  {
    std::lock_guard<std::mutex> lock(g_pipeline_mutex);
    const auto it = g_pipelines.find(state.graphics);
    if (it == g_pipelines.end()) return;
    PipelineRec& rec = it->second;
    rec.indirect_probes = probes + 1;
    rec.indirect_args_known = false;
    if (readable) {
      for (uint32_t i = 0; i < sample_count; ++i) {
        const VkDeviceSize relative = offset + static_cast<VkDeviceSize>(i) * args_stride;
        if (relative + args_size > binding.size) continue;
        uint32_t raw[5] = {};
        if (read_host_memory(dev, binding.memory,
                             static_cast<VkDeviceSize>(binding.offset) + relative, raw,
                             args_size)) {
          rec.indirect_index_count = raw[0];
          rec.indirect_instance_count = raw[1];
          rec.indirect_first_index = raw[2];
          rec.indirect_vertex_offset = static_cast<int32_t>(raw[3]);
          rec.indirect_first_instance = indexed ? raw[4] : 0;
          rec.indirect_args_known = true;
          break;
        }
      }
    }
    rec.indirect_count_value_known = count_known ? 1u : 0u;
    rec.indirect_count_value = count_value;
  }

  if (probes >= 4 || !log_enabled()) return;
  std::string fields;
  fields += "\"pipeline\":" + json_string(hex64(static_cast<uint64_t>(
                reinterpret_cast<uintptr_t>(state.graphics))));
  fields += ",\"indexed\":" + json_bool(indexed);
  fields += ",\"buffer\":" + json_string(hex64(static_cast<uint64_t>(
                reinterpret_cast<uintptr_t>(buffer))));
  fields += ",\"offset\":" + json_u64(offset);
  fields += ",\"drawCount\":" + json_u32(draw_count);
  fields += ",\"stride\":" + json_u32(args_stride);
  fields += ",\"maxDrawCount\":" + json_u32(max_draw_count);
  fields += ",\"hostVisible\":" + json_bool(binding_known && binding.host_visible);
  fields += ",\"hostCoherent\":" + json_bool(binding_known && binding.host_coherent);
  fields += ",\"argsReadable\":" + json_bool(readable);
  fields += ",\"countValueKnown\":" + json_bool(count_known);
  fields += ",\"countValue\":" + json_u32(count_value);

  std::string samples;
  if (readable) {
    for (uint32_t i = 0; i < sample_count; ++i) {
      const VkDeviceSize relative = offset + static_cast<VkDeviceSize>(i) * args_stride;
      if (relative + args_size > binding.size) break;
      uint32_t raw[5] = {};
      if (!read_host_memory(dev, binding.memory,
                            static_cast<VkDeviceSize>(binding.offset) + relative, raw,
                            args_size)) {
        break;
      }
      if (i) samples += ",";
      samples += "{\"indexCount\":" + json_u32(raw[0]);
      samples += ",\"instanceCount\":" + json_u32(raw[1]);
      samples += ",\"firstIndex\":" + json_u32(raw[2]);
      samples += ",\"vertexOffset\":" + json_i64(static_cast<int64_t>(static_cast<int32_t>(raw[3])));
      samples += ",\"firstInstance\":" + json_u32(raw[4]) + "}";
    }
  }
  fields += ",\"args\":[" + samples + "]";
  log_event("draw", "indirect-args", fields);
}

void note_draw(VkCommandBuffer cmd, bool indexed, uint64_t vertex_or_index_count,
               uint32_t instance_count, uint32_t first_instance, uint32_t first_vertex,
               uint32_t first_index, int32_t vertex_offset, uint32_t indirect_count) {
  const Quirks& q = quirks();
  if (!q.enabled || !q.log_draws) return;

  CmdState state = cmd_snapshot(cmd);
  const VkPipeline pipeline =
      state.graphics;
  if (!pipeline) return;

  std::lock_guard<std::mutex> lock(g_pipeline_mutex);
  const auto it = g_pipelines.find(pipeline);
  if (it == g_pipelines.end()) return;
  PipelineRec& rec = it->second;
  if (indexed) {
    rec.indexed_draws.fetch_add(1, std::memory_order_relaxed);
    rec.indices.fetch_add(vertex_or_index_count *
                              (instance_count ? instance_count : 1),
                          std::memory_order_relaxed);
    rec.last_index_count = static_cast<uint32_t>(vertex_or_index_count);
  } else {
    rec.draws.fetch_add(1, std::memory_order_relaxed);
    rec.vertices.fetch_add(vertex_or_index_count * (instance_count ? instance_count : 1),
                           std::memory_order_relaxed);
    rec.last_vertex_count = static_cast<uint32_t>(vertex_or_index_count);
  }
  rec.last_instance_count = instance_count;
  rec.last_first_instance = first_instance;
  rec.last_first_vertex = first_vertex;
  rec.last_first_index = first_index;
  rec.last_vertex_offset = vertex_offset;
  rec.last_indirect_count = indirect_count;
  rec.last_vertex_bindings = state.vertex_bindings;
  rec.last_vertex_first_offset = state.vertex_first_offset;
  rec.last_vertex_buffer0 =
      static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state.vertex_buffers[0]));
  rec.last_index_bound = state.index_bound;
  rec.last_index_offset = state.index_offset;
  rec.last_index_type = state.index_type;
  rec.last_push_size = state.push_size;
  rec.last_set_count = state.set_count;
  for (int i = 0; i < 4; ++i) {
    rec.last_sets[i] = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state.sets[i]));
  }
}

}  // namespace

VkResult hook_create_graphics_pipelines(DeviceCtx* dev, VkPipelineCache cache, uint32_t count,
                                        const VkGraphicsPipelineCreateInfo* infos,
                                        const VkAllocationCallbacks* allocator,
                                        VkPipeline* pipelines) {
  if (!dev || !dev->down.CreateGraphicsPipelines) return VK_ERROR_INITIALIZATION_FAILED;

  const Quirks& q = quirks();
  const bool patch_state =
      q.enabled && count > 0 && infos &&
      (q.force_cull_none || q.force_wireframe || q.force_opaque ||
       q.force_no_stencil || q.force_depth_always || q.force_front_face != 0);
  std::vector<VkGraphicsPipelineCreateInfo> patched;
  std::vector<VkPipelineRasterizationStateCreateInfo> rasters(count);
  std::vector<VkPipelineColorBlendStateCreateInfo> blends(count);
  std::vector<VkPipelineDepthStencilStateCreateInfo> depths(count);
  std::vector<std::vector<VkPipelineColorBlendAttachmentState>> attachments(count);
  const VkGraphicsPipelineCreateInfo* effective = infos;
  if (patch_state) {
    patched.assign(infos, infos + count);
    for (uint32_t i = 0; i < count; ++i) {
      if ((q.force_cull_none || q.force_wireframe || q.force_front_face != 0) &&
          patched[i].pRasterizationState) {
        rasters[i] = *patched[i].pRasterizationState;
        if (q.force_cull_none) rasters[i].cullMode = VK_CULL_MODE_NONE;
        if (q.force_wireframe) rasters[i].polygonMode = VK_POLYGON_MODE_LINE;
        if (q.force_front_face == 1) rasters[i].frontFace = VK_FRONT_FACE_CLOCKWISE;
        if (q.force_front_face == 2) rasters[i].frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        patched[i].pRasterizationState = &rasters[i];
      }
      if (q.force_opaque && patched[i].pColorBlendState &&
          patched[i].pColorBlendState->attachmentCount > 0 &&
          patched[i].pColorBlendState->pAttachments) {
        blends[i] = *patched[i].pColorBlendState;
        attachments[i].assign(blends[i].pAttachments,
                              blends[i].pAttachments + blends[i].attachmentCount);
        for (auto& attachment : attachments[i]) attachment.blendEnable = VK_FALSE;
        blends[i].pAttachments = attachments[i].data();
        patched[i].pColorBlendState = &blends[i];
      }
      if ((q.force_no_stencil || q.force_depth_always) &&
          patched[i].pDepthStencilState) {
        depths[i] = *patched[i].pDepthStencilState;
        if (q.force_no_stencil) depths[i].stencilTestEnable = VK_FALSE;
        if (q.force_depth_always) {
          depths[i].depthTestEnable = VK_TRUE;
          depths[i].depthCompareOp = VK_COMPARE_OP_ALWAYS;
        }
        patched[i].pDepthStencilState = &depths[i];
      }
    }
    effective = patched.data();
  }

  const VkResult result =
      dev->down.CreateGraphicsPipelines(dev->device, cache, count, effective, allocator, pipelines);
  if (infos && pipelines) {
    const bool want_state = q.enabled && q.log_pipelines && log_enabled();
    for (uint32_t i = 0; i < count; ++i) {
      // Log the *effective* create info, not the application's original one:
      // with PVRMINE_FORCE_* the driver sees the patched state, so reporting
      // the unpatched struct made A/B runs unreadable (still cullMode 2).
      const std::string state =
          want_state ? pipeline_state_fields(&effective[i], patch_state) : std::string();
      record_pipeline(pipelines[i], VK_PIPELINE_BIND_POINT_GRAPHICS, infos[i].pStages,
                      infos[i].stageCount,
                      result == VK_SUCCESS && pipelines[i] != VK_NULL_HANDLE, state.c_str());
    }
  } else if (log_enabled()) {
    log_line('W', "PIPELINE create-graphics count=%u result=%s (no stage info)",
             count, result_name(result).c_str());
  }
  return result;
}

VkResult hook_create_compute_pipelines(DeviceCtx* dev, VkPipelineCache cache, uint32_t count,
                                       const VkComputePipelineCreateInfo* infos,
                                       const VkAllocationCallbacks* allocator,
                                       VkPipeline* pipelines) {
  if (!dev || !dev->down.CreateComputePipelines) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.CreateComputePipelines(dev->device, cache, count, infos,
                                                           allocator, pipelines);
  if (infos && pipelines) {
    for (uint32_t i = 0; i < count; ++i) {
      record_pipeline(pipelines[i], VK_PIPELINE_BIND_POINT_COMPUTE, &infos[i].stage, 1,
                      result == VK_SUCCESS && pipelines[i] != VK_NULL_HANDLE);
    }
  }
  return result;
}

void hook_destroy_pipeline(DeviceCtx* dev, VkPipeline pipeline,
                           const VkAllocationCallbacks* allocator) {
  {
    std::lock_guard<std::mutex> lock(g_pipeline_mutex);
    g_pipelines.erase(pipeline);
  }
  if (dev && dev->down.DestroyPipeline) {
    dev->down.DestroyPipeline(dev->device, pipeline, allocator);
  }
}

void hook_cmd_bind_pipeline(DeviceCtx* dev, VkCommandBuffer cmd, VkPipelineBindPoint bind_point,
                            VkPipeline pipeline) {
  const Quirks& q = quirks();
  if (q.enabled && q.log_draws) {
    std::lock_guard<std::mutex> lock(g_cmd_mutex);
    CmdState& state = g_cmds[cmd];
    if (bind_point == VK_PIPELINE_BIND_POINT_COMPUTE) {
      state.compute = pipeline;
    } else {
      state.graphics = pipeline;
    }
  }
  if (dev && dev->down.CmdBindPipeline) {
    dev->down.CmdBindPipeline(cmd, bind_point, pipeline);
  }
}

void hook_cmd_draw(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t vertex_count,
                   uint32_t instance_count, uint32_t first_vertex, uint32_t first_instance) {
  note_draw(cmd, false, vertex_count, instance_count, first_instance, first_vertex, 0, 0, 0);
  if (dev && dev->down.CmdDraw) {
    dev->down.CmdDraw(cmd, vertex_count, instance_count, first_vertex, first_instance);
  }
}

void hook_cmd_draw_indexed(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t index_count,
                           uint32_t instance_count, uint32_t first_index, int32_t vertex_offset,
                           uint32_t first_instance) {
  note_draw(cmd, true, index_count, instance_count, first_instance, 0, first_index,
            vertex_offset, 0);
  if (dev && dev->down.CmdDrawIndexed) {
    dev->down.CmdDrawIndexed(cmd, index_count, instance_count, first_index, vertex_offset,
                              first_instance);
  }
}

void hook_cmd_draw_indirect(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                            VkDeviceSize offset, uint32_t draw_count, uint32_t stride) {
  note_draw(cmd, false, 0, 0, 0, 0, 0, 0, draw_count);
  note_indirect_args(dev, cmd, buffer, offset, false, draw_count, stride, VK_NULL_HANDLE, 0,
                     draw_count);
  if (dev && dev->down.CmdDrawIndirect) {
    dev->down.CmdDrawIndirect(cmd, buffer, offset, draw_count, stride);
  }
}

void hook_cmd_draw_indexed_indirect(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                    VkDeviceSize offset, uint32_t draw_count, uint32_t stride) {
  note_draw(cmd, true, 0, 0, 0, 0, 0, 0, draw_count);
  note_indirect_args(dev, cmd, buffer, offset, true, draw_count, stride, VK_NULL_HANDLE, 0,
                     draw_count);
  if (dev && dev->down.CmdDrawIndexedIndirect) {
    dev->down.CmdDrawIndexedIndirect(cmd, buffer, offset, draw_count, stride);
  }
}

void hook_cmd_draw_indirect_count(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                  VkDeviceSize offset, VkBuffer count_buffer,
                                  VkDeviceSize count_buffer_offset, uint32_t max_draw_count,
                                  uint32_t stride) {
  note_draw(cmd, false, 0, 0, 0, 0, 0, 0, max_draw_count);
  note_indirect_args(dev, cmd, buffer, offset, false, max_draw_count, stride, count_buffer,
                     count_buffer_offset, max_draw_count);
  if (dev && dev->down.CmdDrawIndirectCount) {
    dev->down.CmdDrawIndirectCount(cmd, buffer, offset, count_buffer, count_buffer_offset,
                                   max_draw_count, stride);
  }
}

void hook_cmd_draw_indexed_indirect_count(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                          VkDeviceSize offset, VkBuffer count_buffer,
                                          VkDeviceSize count_buffer_offset,
                                          uint32_t max_draw_count, uint32_t stride) {
  note_draw(cmd, true, 0, 0, 0, 0, 0, 0, max_draw_count);
  note_indirect_args(dev, cmd, buffer, offset, true, max_draw_count, stride, count_buffer,
                     count_buffer_offset, max_draw_count);
  if (dev && dev->down.CmdDrawIndexedIndirectCount) {
    dev->down.CmdDrawIndexedIndirectCount(cmd, buffer, offset, count_buffer,
                                          count_buffer_offset, max_draw_count, stride);
  }
}

void hook_cmd_dispatch(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t group_count_x,
                       uint32_t group_count_y, uint32_t group_count_z) {
  const Quirks& q = quirks();
  if (q.enabled && q.log_draws) {
    CmdState state = cmd_snapshot(cmd);
    if (state.compute) {
      std::lock_guard<std::mutex> lock(g_pipeline_mutex);
      const auto it = g_pipelines.find(state.compute);
      if (it != g_pipelines.end()) {
        it->second.dispatches.fetch_add(1, std::memory_order_relaxed);
        it->second.workgroups.fetch_add(
            static_cast<uint64_t>(group_count_x) * group_count_y * group_count_z,
            std::memory_order_relaxed);
        it->second.last_push_size = state.push_size;
        it->second.last_set_count = state.set_count;
        for (int i = 0; i < 4; ++i) {
          it->second.last_sets[i] =
              static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state.sets[i]));
        }
      }
    }
  }
  if (dev && dev->down.CmdDispatch) {
    dev->down.CmdDispatch(cmd, group_count_x, group_count_y, group_count_z);
  }
}

void hook_cmd_bind_descriptor_sets(DeviceCtx* dev, VkCommandBuffer cmd,
                                   VkPipelineBindPoint bind_point, VkPipelineLayout layout,
                                   uint32_t first_set, uint32_t descriptor_set_count,
                                   const VkDescriptorSet* descriptor_sets,
                                   uint32_t dynamic_offset_count,
                                   const uint32_t* dynamic_offsets) {
  (void)layout;
  (void)bind_point;
  (void)dynamic_offset_count;
  (void)dynamic_offsets;
  const Quirks& q = quirks();
  if (q.enabled && q.log_draws && descriptor_sets) {
    std::lock_guard<std::mutex> lock(g_cmd_mutex);
    CmdState& state = g_cmds[cmd];
    for (uint32_t i = 0; i < descriptor_set_count; ++i) {
      const uint32_t slot = first_set + i;
      if (slot < 4) state.sets[slot] = descriptor_sets[i];
      if (slot + 1 > state.set_count) state.set_count = slot + 1 > 4 ? 4 : slot + 1;
    }
  }
  if (dev && dev->down.CmdBindDescriptorSets) {
    dev->down.CmdBindDescriptorSets(cmd, bind_point, layout, first_set, descriptor_set_count,
                                    descriptor_sets, dynamic_offset_count, dynamic_offsets);
  }
}

void hook_cmd_push_constants(DeviceCtx* dev, VkCommandBuffer cmd, VkPipelineLayout layout,
                             VkShaderStageFlags stage_flags, uint32_t offset, uint32_t size,
                             const void* values) {
  (void)layout;
  (void)stage_flags;
  (void)offset;
  const Quirks& q = quirks();
  if (q.enabled && q.log_draws) {
    std::lock_guard<std::mutex> lock(g_cmd_mutex);
    g_cmds[cmd].push_size = size;
  }
  if (dev && dev->down.CmdPushConstants) {
    dev->down.CmdPushConstants(cmd, layout, stage_flags, offset, size, values);
  }
}

VkResult hook_create_sampler(DeviceCtx* dev, const VkSamplerCreateInfo* create_info,
                             const VkAllocationCallbacks* allocator, VkSampler* sampler) {
  if (!dev || !dev->down.CreateSampler) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.CreateSampler(dev->device, create_info, allocator, sampler);

  if (result == VK_SUCCESS && log_enabled() && create_info) {
    if (const auto* conv = chain_find<VkSamplerYcbcrConversionCreateInfo>(
            const_cast<void*>(create_info->pNext),
            VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO_KHR)) {
      std::string fields;
      fields += "\"format\":" + json_string(format_name(conv->format));
      fields += ",\"ycbcrModel\":" + json_u32(static_cast<uint32_t>(conv->ycbcrModel));
      fields += ",\"ycbcrRange\":" + json_u32(static_cast<uint32_t>(conv->ycbcrRange));
      fields += ",\"componentR\":" + json_u32(static_cast<uint32_t>(conv->components.r));
      fields += ",\"componentG\":" + json_u32(static_cast<uint32_t>(conv->components.g));
      fields += ",\"componentB\":" + json_u32(static_cast<uint32_t>(conv->components.b));
      fields += ",\"componentA\":" + json_u32(static_cast<uint32_t>(conv->components.a));
      fields += ",\"xChromaOffset\":" + json_u32(static_cast<uint32_t>(conv->xChromaOffset));
      fields += ",\"yChromaOffset\":" + json_u32(static_cast<uint32_t>(conv->yChromaOffset));
      fields += ",\"chromaFilter\":" + json_u32(static_cast<uint32_t>(conv->chromaFilter));
      fields += ",\"forceExplicitReconstruction\":" + json_bool(conv->forceExplicitReconstruction != 0);
      log_event("sampler", "ycbcr-create", fields);
      log_line('I',
               "SAMPLER ycbcr format=%s model=%u range=%u chroma=(%u,%u) filter=%u",
               format_name(conv->format).c_str(), static_cast<unsigned>(conv->ycbcrModel),
               static_cast<unsigned>(conv->ycbcrRange),
               static_cast<unsigned>(conv->xChromaOffset),
               static_cast<unsigned>(conv->yChromaOffset),
               static_cast<unsigned>(conv->chromaFilter));
    }
  }
  return result;
}

// ---------------------------------------------------------------------------
// M3.2: queue family tracking, image-view logging, vertex-input tracking
// ---------------------------------------------------------------------------

namespace {

std::string image_aspect_array(VkImageAspectFlags aspect) {
  std::vector<std::string> out;
  if (aspect & VK_IMAGE_ASPECT_COLOR_BIT) out.push_back("\"COLOR\"");
  if (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) out.push_back("\"DEPTH\"");
  if (aspect & VK_IMAGE_ASPECT_STENCIL_BIT) out.push_back("\"STENCIL\"");
  if (aspect & VK_IMAGE_ASPECT_PLANE_0_BIT) out.push_back("\"PLANE_0\"");
  if (aspect & VK_IMAGE_ASPECT_PLANE_1_BIT) out.push_back("\"PLANE_1\"");
  if (aspect & VK_IMAGE_ASPECT_PLANE_2_BIT) out.push_back("\"PLANE_2\"");
  return json_array(out.data(), out.size());
}

VkFormat image_format_of(VkImage image) {
  std::lock_guard<std::mutex> lock(g_image_mutex);
  const auto it = g_image_formats.find(image);
  return it == g_image_formats.end() ? VK_FORMAT_UNDEFINED : it->second;
}

}  // namespace

void note_device_queues(DeviceCtx* dev, const VkDeviceCreateInfo* create_info) {
  if (!dev || !create_info) return;
  std::lock_guard<std::mutex> lock(dev->queues_mutex);
  dev->enabled_queue_families.clear();
  for (uint32_t i = 0; i < create_info->queueCreateInfoCount; ++i) {
    dev->enabled_queue_families.push_back(create_info->pQueueCreateInfos[i].queueFamilyIndex);
  }
}

uint32_t queue_family_for(DeviceCtx* dev, VkQueue queue) {
  if (!dev) return UINT32_MAX;
  std::lock_guard<std::mutex> lock(dev->queues_mutex);
  const auto it = dev->queue_families.find(queue);
  if (it != dev->queue_families.end()) return it->second;
  return UINT32_MAX;
}

void hook_get_device_queue(DeviceCtx* dev, uint32_t family_index, uint32_t queue_index,
                           VkQueue* queue) {
  if (!queue) return;
  *queue = VK_NULL_HANDLE;
  if (!dev || !dev->down.GetDeviceQueue) return;
  dev->down.GetDeviceQueue(dev->device, family_index, queue_index, queue);
  if (*queue) {
    std::lock_guard<std::mutex> lock(dev->queues_mutex);
    dev->queue_families[*queue] = family_index;
  }
}

void hook_get_device_queue2(DeviceCtx* dev, const VkDeviceQueueInfo2* info, VkQueue* queue) {
  if (!queue) return;
  *queue = VK_NULL_HANDLE;
  if (!dev || !info) return;
  if (dev->down.GetDeviceQueue2) {
    dev->down.GetDeviceQueue2(dev->device, info, queue);
  } else if (dev->down.GetDeviceQueue && info->flags == 0) {
    // vkGetDeviceQueue2 may be missing from a driver proc table; flags==0 is
    // equivalent to vkGetDeviceQueue on the same family/index.
    dev->down.GetDeviceQueue(dev->device, info->queueFamilyIndex, info->queueIndex, queue);
  }
  if (*queue) {
    std::lock_guard<std::mutex> lock(dev->queues_mutex);
    dev->queue_families[*queue] = info->queueFamilyIndex;
  }
}

VkResult hook_create_image_view(DeviceCtx* dev, const VkImageViewCreateInfo* create_info,
                                const VkAllocationCallbacks* allocator, VkImageView* view) {
  if (!dev || !dev->down.CreateImageView) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result =
      dev->down.CreateImageView(dev->device, create_info, allocator, view);
  if (result == VK_SUCCESS && view && *view && create_info) {
    std::lock_guard<std::mutex> lock(g_view_mutex);
    g_view_formats[*view] = create_info->format;
  }

  const Quirks& q = quirks();
  if (result == VK_SUCCESS && q.enabled && q.log_views && log_enabled() && create_info) {
    const VkFormat image_format = image_format_of(create_info->image);
    std::string fields;
    fields += "\"image\":" + json_string(hex64(static_cast<uint64_t>(
        reinterpret_cast<uintptr_t>(create_info->image))));
    fields += ",\"imageFormat\":" + json_string(format_name(image_format));
    fields += ",\"viewFormat\":" + json_string(format_name(create_info->format));
    fields += ",\"viewType\":" + json_u32(static_cast<uint32_t>(create_info->viewType));
    fields += ",\"aspect\":" + image_aspect_array(create_info->subresourceRange.aspectMask);
    fields += ",\"baseMip\":" + json_u32(create_info->subresourceRange.baseMipLevel);
    fields += ",\"levelCount\":" + json_u32(create_info->subresourceRange.levelCount);
    fields += ",\"baseLayer\":" + json_u32(create_info->subresourceRange.baseArrayLayer);
    fields += ",\"layerCount\":" + json_u32(create_info->subresourceRange.layerCount);
    fields += ",\"components\":[" +
              json_u32(static_cast<uint32_t>(create_info->components.r)) + "," +
              json_u32(static_cast<uint32_t>(create_info->components.g)) + "," +
              json_u32(static_cast<uint32_t>(create_info->components.b)) + "," +
              json_u32(static_cast<uint32_t>(create_info->components.a)) + "]";
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("view", "create", fields);
  }
  return result;
}

void hook_destroy_image_view(DeviceCtx* dev, VkImageView view,
                             const VkAllocationCallbacks* allocator) {
  {
    std::lock_guard<std::mutex> lock(g_view_mutex);
    g_view_formats.erase(view);
  }
  if (dev && dev->down.DestroyImageView) dev->down.DestroyImageView(dev->device, view, allocator);
}

VkResult hook_create_buffer(DeviceCtx* dev, const VkBufferCreateInfo* create_info,
                            const VkAllocationCallbacks* allocator, VkBuffer* buffer) {
  if (!dev || !create_info || !dev->down.CreateBuffer) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result =
      dev->down.CreateBuffer(dev->device, create_info, allocator, buffer);
  if (result == VK_SUCCESS && buffer && *buffer) {
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    BufferBinding& binding = g_buffers[*buffer];
    binding.size = create_info->size;
  }
  return result;
}

VkResult hook_bind_buffer_memory(DeviceCtx* dev, VkBuffer buffer, VkDeviceMemory memory,
                                 VkDeviceSize memory_offset) {
  if (!dev || !dev->down.BindBufferMemory) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result =
      dev->down.BindBufferMemory(dev->device, buffer, memory, memory_offset);
  if (result == VK_SUCCESS) {
    BufferBinding binding;
    {
      std::lock_guard<std::mutex> lock(g_buffer_mutex);
      const auto it = g_buffers.find(buffer);
      if (it != g_buffers.end()) binding = it->second;
      const auto type = g_memory_types.find(memory);
      if (type != g_memory_types.end()) binding.memory_type = type->second;
      binding.memory = memory;
      binding.offset = memory_offset;
    }
    if (dev->inst && dev->inst->down.GetPhysicalDeviceMemoryProperties &&
        binding.memory_type != UINT32_MAX) {
      VkPhysicalDeviceMemoryProperties props{};
      dev->inst->down.GetPhysicalDeviceMemoryProperties(dev->physical, &props);
      if (binding.memory_type < props.memoryTypeCount) {
        const VkMemoryPropertyFlags flags =
            props.memoryTypes[binding.memory_type].propertyFlags;
        binding.host_visible = (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
        binding.host_coherent = (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
      }
    }
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    g_buffers[buffer] = binding;
  }
  return result;
}

void hook_destroy_buffer(DeviceCtx* dev, VkBuffer buffer,
                         const VkAllocationCallbacks* allocator) {
  {
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    g_buffers.erase(buffer);
  }
  if (dev && dev->down.DestroyBuffer) dev->down.DestroyBuffer(dev->device, buffer, allocator);
}

VkResult hook_map_memory(DeviceCtx* dev, VkDeviceMemory memory, VkDeviceSize offset,
                         VkDeviceSize size, VkMemoryMapFlags flags, void** data) {
  if (!dev || !dev->down.MapMemory) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result =
      dev->down.MapMemory(dev->device, memory, offset, size, flags, data);
  if (result == VK_SUCCESS && data && *data) {
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    MappedRange& range = g_mapped_ranges[memory];
    range.ptr = *data;
    range.offset = offset;
    range.size = size == VK_WHOLE_SIZE ? UINT64_MAX - offset : size;
  }
  return result;
}

void hook_unmap_memory(DeviceCtx* dev, VkDeviceMemory memory) {
  {
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    g_mapped_ranges.erase(memory);
  }
  if (dev && dev->down.UnmapMemory) dev->down.UnmapMemory(dev->device, memory);
}

void hook_update_descriptor_sets(DeviceCtx* dev, uint32_t descriptor_write_count,
                                 const VkWriteDescriptorSet* descriptor_writes,
                                 uint32_t descriptor_copy_count,
                                 const VkCopyDescriptorSet* descriptor_copies) {
  (void)descriptor_copy_count;
  (void)descriptor_copies;
  const Quirks& q = quirks();
  const bool want_log = q.enabled && q.log_descriptors && log_enabled();
  if (want_log && descriptor_writes) {
    static std::atomic<uint32_t> emitted{0};
    for (uint32_t i = 0; i < descriptor_write_count; ++i) {
      const VkWriteDescriptorSet& w = descriptor_writes[i];
      const bool image_type =
          w.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
          w.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ||
          w.descriptorType == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT ||
          w.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
      if (!image_type || !w.pImageInfo) continue;
      if (emitted.fetch_add(1, std::memory_order_relaxed) >= 4000) break;
      for (uint32_t j = 0; j < w.descriptorCount; ++j) {
        const VkDescriptorImageInfo& info = w.pImageInfo[j];
        std::string fields;
        fields += "\"set\":" + json_string(hex64(static_cast<uint64_t>(
                      reinterpret_cast<uintptr_t>(w.dstSet))));
        fields += ",\"binding\":" + json_u32(w.dstBinding);
        fields += ",\"arrayElement\":" + json_u32(w.dstArrayElement + j);
        fields += ",\"type\":" + json_u32(static_cast<uint32_t>(w.descriptorType));
        fields += ",\"imageView\":" + json_string(hex64(static_cast<uint64_t>(
                      reinterpret_cast<uintptr_t>(info.imageView))));
        fields += ",\"viewFormat\":" + json_string(format_name(view_format_of(info.imageView)));
        fields += ",\"sampler\":" + json_string(hex64(static_cast<uint64_t>(
                      reinterpret_cast<uintptr_t>(info.sampler))));
        fields += ",\"imageLayout\":" + json_u32(static_cast<uint32_t>(info.imageLayout));
        log_event("descriptor", "update", fields);
      }
    }
  }
  if (dev && dev->down.UpdateDescriptorSets) {
    dev->down.UpdateDescriptorSets(dev->device, descriptor_write_count, descriptor_writes,
                                   descriptor_copy_count, descriptor_copies);
  }
}

void hook_cmd_bind_vertex_buffers(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t first_binding,
                                  uint32_t binding_count, const VkBuffer* buffers,
                                  const VkDeviceSize* offsets) {
  const Quirks& q = quirks();
  if (q.enabled && q.log_bindings && q.log_draws) {
    std::lock_guard<std::mutex> lock(g_cmd_mutex);
    CmdState& state = g_cmds[cmd];
    state.vertex_bindings = first_binding + binding_count;
    if (offsets && binding_count > 0) state.vertex_first_offset = offsets[0];
    for (uint32_t i = 0; i < binding_count && first_binding + i < 8; ++i) {
      state.vertex_buffers[first_binding + i] = buffers ? buffers[i] : VK_NULL_HANDLE;
      state.vertex_offsets[first_binding + i] = offsets ? offsets[i] : 0;
    }
  }
  if (dev && dev->down.CmdBindVertexBuffers) {
    dev->down.CmdBindVertexBuffers(cmd, first_binding, binding_count, buffers, offsets);
  }
}

void hook_cmd_bind_vertex_buffers2(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t first_binding,
                                   uint32_t binding_count, const VkBuffer* buffers,
                                   const VkDeviceSize* offsets, const VkDeviceSize* sizes,
                                   const VkDeviceSize* strides) {
  const Quirks& q = quirks();
  if (q.enabled && q.log_bindings && q.log_draws) {
    std::lock_guard<std::mutex> lock(g_cmd_mutex);
    CmdState& state = g_cmds[cmd];
    state.vertex_bindings = first_binding + binding_count;
    if (offsets && binding_count > 0) state.vertex_first_offset = offsets[0];
    for (uint32_t i = 0; i < binding_count && first_binding + i < 8; ++i) {
      state.vertex_buffers[first_binding + i] = buffers ? buffers[i] : VK_NULL_HANDLE;
      state.vertex_offsets[first_binding + i] = offsets ? offsets[i] : 0;
    }
  }
  if (dev && dev->down.CmdBindVertexBuffers2) {
    dev->down.CmdBindVertexBuffers2(cmd, first_binding, binding_count, buffers, offsets, sizes,
                                    strides);
  }
}

void hook_cmd_bind_index_buffer(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                VkDeviceSize offset, VkIndexType index_type) {
  const Quirks& q = quirks();
  if (q.enabled && q.log_bindings && q.log_draws) {
    std::lock_guard<std::mutex> lock(g_cmd_mutex);
    CmdState& state = g_cmds[cmd];
    state.index_bound = buffer != VK_NULL_HANDLE;
    state.index_offset = offset;
    state.index_type = static_cast<uint32_t>(index_type);
  }
  if (dev && dev->down.CmdBindIndexBuffer) {
    dev->down.CmdBindIndexBuffer(cmd, buffer, offset, index_type);
  }
}

void hook_cmd_pipeline_barrier(DeviceCtx* dev, VkCommandBuffer cmd,
                               VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage,
                               VkDependencyFlags dependency_flags,
                               uint32_t memory_barrier_count, const VkMemoryBarrier* memory_barriers,
                               uint32_t buffer_barrier_count,
                               const VkBufferMemoryBarrier* buffer_barriers,
                               uint32_t image_barrier_count,
                               const VkImageMemoryBarrier* image_barriers) {
  if (!dev || !dev->down.CmdPipelineBarrier) return;
  const uint64_t index = dev->barriers.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled() && json_bool_env("PVRMINE_LOG_BARRIERS", true)) {
    const bool verbose = index <= 200 || (index % 500) == 0;
    if (verbose) {
      std::string fields;
      fields += "\"index\":" + json_u64(index);
      fields += ",\"api\":\"vkCmdPipelineBarrier\"";
      fields += ",\"srcStage\":" + stage_flags_array(src_stage);
      fields += ",\"dstStage\":" + stage_flags_array(dst_stage);
      fields += ",\"dependencyFlags\":" + json_u32(dependency_flags);
      fields += ",\"memoryBarriers\":" + json_u32(memory_barrier_count);
      fields += ",\"bufferBarriers\":" + json_u32(buffer_barrier_count);
      fields += ",\"imageBarriers\":" + json_u32(image_barrier_count);

      std::vector<std::string> images;
      const uint32_t limit = image_barrier_count < 16 ? image_barrier_count : 16;
      for (uint32_t i = 0; i < limit; ++i) {
        const VkImageMemoryBarrier& b = image_barriers[i];
        std::string e = "{";
        e += "\"oldLayout\":" + json_u32(static_cast<uint32_t>(b.oldLayout));
        e += ",\"newLayout\":" + json_u32(static_cast<uint32_t>(b.newLayout));
        e += ",\"srcAccess\":" + access_flags_array(b.srcAccessMask);
        e += ",\"dstAccess\":" + access_flags_array(b.dstAccessMask);
        e += ",\"srcQueueFamily\":" + json_u32(b.srcQueueFamilyIndex);
        e += ",\"dstQueueFamily\":" + json_u32(b.dstQueueFamilyIndex);
        e += ",\"subresourceRange\":{";
        e += "\"aspect\":" + json_u32(b.subresourceRange.aspectMask);
        e += ",\"baseMip\":" + json_u32(b.subresourceRange.baseMipLevel);
        e += ",\"levelCount\":" + json_u32(b.subresourceRange.levelCount);
        e += ",\"baseLayer\":" + json_u32(b.subresourceRange.baseArrayLayer);
        e += ",\"layerCount\":" + json_u32(b.subresourceRange.layerCount);
        e += "}}";
        images.push_back(e);
      }
      fields += ",\"images\":" + json_array(images.data(), images.size());
      log_event("barrier", "record", fields);
    }
  }

  dev->down.CmdPipelineBarrier(cmd, src_stage, dst_stage, dependency_flags,
                               memory_barrier_count, memory_barriers, buffer_barrier_count,
                               buffer_barriers, image_barrier_count, image_barriers);
}

void hook_cmd_pipeline_barrier2(DeviceCtx* dev, VkCommandBuffer cmd,
                                const VkDependencyInfo* dependency_info) {
  if (!dev || !dev->down.CmdPipelineBarrier2) return;
  const uint64_t index = dev->barriers.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled() && dependency_info && json_bool_env("PVRMINE_LOG_BARRIERS", true)) {
    const bool verbose = index <= 200 || (index % 500) == 0;
    if (verbose) {
      std::string fields;
      fields += "\"index\":" + json_u64(index);
      fields += ",\"api\":\"vkCmdPipelineBarrier2\"";
      fields += ",\"dependencyFlags\":" + json_u32(dependency_info->dependencyFlags);
      fields += ",\"memoryBarriers\":" + json_u32(dependency_info->memoryBarrierCount);
      fields += ",\"bufferBarriers\":" + json_u32(dependency_info->bufferMemoryBarrierCount);
      fields += ",\"imageBarriers\":" + json_u32(dependency_info->imageMemoryBarrierCount);

      std::vector<std::string> images;
      const uint32_t limit =
          dependency_info->imageMemoryBarrierCount < 16 ? dependency_info->imageMemoryBarrierCount : 16;
      for (uint32_t i = 0; i < limit; ++i) {
        const VkImageMemoryBarrier2& b = dependency_info->pImageMemoryBarriers[i];
        std::string e = "{";
        e += "\"srcStage\":" + stage_flags_array(b.srcStageMask);
        e += ",\"dstStage\":" + stage_flags_array(b.dstStageMask);
        e += ",\"srcAccess\":" + access_flags_array(b.srcAccessMask);
        e += ",\"dstAccess\":" + access_flags_array(b.dstAccessMask);
        e += ",\"oldLayout\":" + json_u32(static_cast<uint32_t>(b.oldLayout));
        e += ",\"newLayout\":" + json_u32(static_cast<uint32_t>(b.newLayout));
        e += ",\"subresourceRange\":{";
        e += "\"aspect\":" + json_u32(b.subresourceRange.aspectMask);
        e += ",\"baseMip\":" + json_u32(b.subresourceRange.baseMipLevel);
        e += ",\"levelCount\":" + json_u32(b.subresourceRange.levelCount);
        e += ",\"baseLayer\":" + json_u32(b.subresourceRange.baseArrayLayer);
        e += ",\"layerCount\":" + json_u32(b.subresourceRange.layerCount);
        e += "}}";
        images.push_back(e);
      }
      fields += ",\"images\":" + json_array(images.data(), images.size());
      log_event("barrier", "record", fields);
    }
  }

  dev->down.CmdPipelineBarrier2(cmd, dependency_info);
}

VkResult hook_queue_submit(DeviceCtx* dev, VkQueue queue, uint32_t submit_count,
                           const VkSubmitInfo* submits, VkFence fence) {
  if (!dev || !dev->down.QueueSubmit) return VK_ERROR_INITIALIZATION_FAILED;
  const uint64_t index = dev->submits.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"begin\"";
    fields += ",\"submitCount\":" + json_u32(submit_count);
    uint32_t cmd_buffers = 0;
    uint32_t waits = 0;
    uint32_t signals = 0;
    for (uint32_t i = 0; i < submit_count; ++i) {
      cmd_buffers += submits[i].commandBufferCount;
      waits += submits[i].waitSemaphoreCount;
      signals += submits[i].signalSemaphoreCount;
    }
    fields += ",\"commandBuffers\":" + json_u32(cmd_buffers);
    fields += ",\"waitSemaphores\":" + json_u32(waits);
    fields += ",\"signalSemaphores\":" + json_u32(signals);
    log_event("submit", "queue", fields);
    log_flush();
  }

  const VkResult result = dev->down.QueueSubmit(queue, submit_count, submits, fence);

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"end\"";
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("submit", "queue", fields);
    log_flush();
  }
  return result;
}

VkResult hook_queue_submit2(DeviceCtx* dev, VkQueue queue, uint32_t submit_count,
                            const VkSubmitInfo2* submits, VkFence fence) {
  if (!dev || !dev->down.QueueSubmit2) return VK_ERROR_INITIALIZATION_FAILED;
  const uint64_t index = dev->submits.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled()) {
    uint32_t cmd_buffers = 0;
    uint32_t waits = 0;
    uint32_t signals = 0;
    for (uint32_t i = 0; i < submit_count; ++i) {
      cmd_buffers += submits[i].commandBufferInfoCount;
      waits += submits[i].waitSemaphoreInfoCount;
      signals += submits[i].signalSemaphoreInfoCount;
    }
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"begin\"";
    fields += ",\"api\":\"vkQueueSubmit2\"";
    fields += ",\"submitCount\":" + json_u32(submit_count);
    fields += ",\"commandBuffers\":" + json_u32(cmd_buffers);
    fields += ",\"waitSemaphores\":" + json_u32(waits);
    fields += ",\"signalSemaphores\":" + json_u32(signals);
    log_event("submit", "queue", fields);
    log_flush();
  }

  const VkResult result = dev->down.QueueSubmit2(queue, submit_count, submits, fence);

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"end\"";
    fields += ",\"api\":\"vkQueueSubmit2\"";
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("submit", "queue", fields);
    log_flush();
  }
  return result;
}

// ---------------------------------------------------------------------------
// M2 frame dump
// ---------------------------------------------------------------------------
namespace {

struct SwapchainInfo {
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkExtent2D extent{0, 0};
  VkImageUsageFlags usage = 0;
  // Queue family the swapchain was created for. VK_QUEUE_FAMILY_IGNORED means
  // CONCURRENT sharing, where any enabled family is allowed.
  uint32_t queue_family = UINT32_MAX;
  std::vector<VkImage> images;
};

std::mutex g_swapchain_mutex;
std::unordered_map<VkSwapchainKHR, SwapchainInfo> g_swapchains;
// Most recently created swapchain's format/extent/usage. Used only as a
// fallback at dump time if the presented handle was never registered.
SwapchainInfo g_last_swapchain;
bool g_has_last_swapchain = false;
// Once a dump submission times out the GPU may still read the copy buffer and
// command buffer. Freeing them caused a use-after-free/hang on BXM, so later
// dump triggers are skipped for the rest of the process instead of retrying.
std::atomic<bool> g_dump_disabled{false};

uint32_t bytes_per_texel(VkFormat format) {
  switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
      return 4;
    default:
      return 0;
  }
}

bool write_ppm(const std::string& path, const uint8_t* rgba, uint32_t width, uint32_t height,
               bool bgra, bool* green_heavy, double* avg_rgb) {
  std::vector<uint8_t> rgb(static_cast<size_t>(width) * height * 3);
  double sr = 0, sg = 0, sb = 0;
  uint64_t greenish = 0;
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const uint8_t* p = rgba + (static_cast<size_t>(y) * width + x) * 4;
      const uint8_t r = bgra ? p[2] : p[0];
      const uint8_t g = p[1];
      const uint8_t b = bgra ? p[0] : p[2];
      uint8_t* o = rgb.data() + (static_cast<size_t>(y) * width + x) * 3;
      o[0] = r;
      o[1] = g;
      o[2] = b;
      sr += r;
      sg += g;
      sb += b;
      if (g > static_cast<int>(r) * 2 + 8 && g > static_cast<int>(b) * 2 + 8) ++greenish;
    }
  }
  const double px = static_cast<double>(width) * height;
  if (avg_rgb) {
    avg_rgb[0] = sr / px;
    avg_rgb[1] = sg / px;
    avg_rgb[2] = sb / px;
  }
  if (green_heavy) *green_heavy = greenish * 100.0 / px > 15.0;

  std::string header = "P6\n" + std::to_string(width) + " " + std::to_string(height) + "\n255\n";
  std::vector<uint8_t> blob;
  blob.reserve(header.size() + rgb.size());
  blob.insert(blob.end(), header.begin(), header.end());
  blob.insert(blob.end(), rgb.begin(), rgb.end());
  return write_file(path, blob.data(), blob.size());
}

uint32_t find_memory_type(const VkPhysicalDeviceMemoryProperties& mem, uint32_t bits,
                          VkMemoryPropertyFlags want) {
  for (uint32_t i = 0; i < mem.memoryTypeCount; ++i) {
    if ((bits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & want) == want) return i;
  }
  return UINT32_MAX;
}

uint32_t find_queue_family(DeviceCtx* dev, VkQueue queue) {
  (void)queue;
  if (!dev || !dev->inst || !dev->inst->down.GetPhysicalDeviceQueueFamilyProperties) return 0;
  uint32_t count = 0;
  dev->inst->down.GetPhysicalDeviceQueueFamilyProperties(dev->physical, &count, nullptr);
  if (count == 0) return 0;
  std::vector<VkQueueFamilyProperties> families(count);
  dev->inst->down.GetPhysicalDeviceQueueFamilyProperties(dev->physical, &count, families.data());
  uint32_t fallback = UINT32_MAX;
  for (uint32_t i = 0; i < count; ++i) {
    if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) return i;
    if ((families[i].queueFlags & VK_QUEUE_TRANSFER_BIT) && fallback == UINT32_MAX) fallback = i;
  }
  return fallback == UINT32_MAX ? 0 : fallback;
}

void dump_swapchain_image(DeviceCtx* dev, VkQueue queue, VkSwapchainKHR swapchain,
                          uint32_t image_index, uint64_t present_index) {
  // Every failure branch emits a structured event. Earlier versions returned
  // silently on most paths, which made a broken dump indistinguishable from
  // "frame not reached yet" when only the JSONL log was available.
  bool reported = false;
  bool fail_emitted = false;
  uint32_t reported_family = queue_family_for(dev, queue);
  auto fail = [&](const std::string& reason) {
    fail_emitted = true;
    std::string fields;
    fields += "\"frame\":" + json_u64(present_index);
    fields += ",\"reason\":" + json_string(reason);
    fields += ",\"queueFamily\":" + json_u32(reported_family);
    log_event("dump", "failed", fields);
    log_line('W', "DUMP frame=%llu failed: %s", static_cast<unsigned long long>(present_index),
             reason.c_str());
  };

  SwapchainInfo info;
  bool have_info = false;
  {
    std::lock_guard<std::mutex> lock(g_swapchain_mutex);
    auto it = g_swapchains.find(swapchain);
    if (it != g_swapchains.end()) {
      info = it->second;
      have_info = true;
    } else if (g_has_last_swapchain && dev && dev->down.GetSwapchainImagesKHR) {
      // Lazy fallback: the presented swapchain was created before the dump
      // registry saw it (or registration raced). Fetch its images now and
      // reuse the most recent creation's format/extent/usage.
      info = g_last_swapchain;
      uint32_t image_count = 0;
      if (dev->down.GetSwapchainImagesKHR(dev->device, swapchain, &image_count, nullptr) ==
              VK_SUCCESS &&
          image_count > 0) {
        std::vector<VkImage> images(image_count);
        if (dev->down.GetSwapchainImagesKHR(dev->device, swapchain, &image_count,
                                            images.data()) == VK_SUCCESS) {
          images.resize(image_count);
          info.images = images;
          g_swapchains[swapchain] = info;
          have_info = true;
          log_line('W', "DUMP frame=%llu lazily registered swapchain with %u images",
                   static_cast<unsigned long long>(present_index), image_count);
        }
      }
    }
  }
  if (!have_info) {
    fail("swapchain-not-registered");
    return;
  }
  const uint32_t bpp = bytes_per_texel(info.format);
  if (bpp == 0) {
    fail("unsupported-format:" + format_name(info.format));
    return;
  }
  if (!(info.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) {
    fail("missing-transfer-src-usage");
    return;
  }
  if (image_index >= info.images.size()) {
    fail("image-index-out-of-range");
    return;
  }
  const uint32_t width = info.extent.width;
  const uint32_t height = info.extent.height;
  if (width == 0 || height == 0) {
    fail("zero-extent");
    return;
  }
  const VkDeviceSize size = static_cast<VkDeviceSize>(width) * height * bpp;

  DeviceDispatch& d = dev->down;
  if (!d.CreateBuffer || !d.GetBufferMemoryRequirements || !d.AllocateMemory ||
      !d.BindBufferMemory || !d.CreateCommandPool || !d.AllocateCommandBuffers ||
      !d.BeginCommandBuffer || !d.EndCommandBuffer || !d.CmdCopyImageToBuffer ||
      !d.CreateFence || !d.WaitForFences || !d.MapMemory || !d.CmdPipelineBarrier ||
      !d.QueueSubmit || !dev->inst || !dev->inst->down.GetPhysicalDeviceMemoryProperties) {
    fail("device-functions-unavailable");
    return;
  }
  // Make sure the application's rendering submit has completed so the image is
  // stable in PRESENT_SRC when we touch it.
  if (d.QueueWaitIdle && d.QueueWaitIdle(queue) != VK_SUCCESS) {
    fail("queue-wait-idle-failed");
    return;
  }

  VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  buffer_info.size = size;
  buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VkBuffer buffer = VK_NULL_HANDLE;
  if (d.CreateBuffer(dev->device, &buffer_info, nullptr, &buffer) != VK_SUCCESS) {
    fail("create-buffer-failed");
    return;
  }

  VkMemoryRequirements req{};
  d.GetBufferMemoryRequirements(dev->device, buffer, &req);
  VkPhysicalDeviceMemoryProperties mem{};
  dev->inst->down.GetPhysicalDeviceMemoryProperties(dev->physical, &mem);
  const uint32_t type = find_memory_type(mem, req.memoryTypeBits,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (type == UINT32_MAX) {
    fail("no-host-visible-coherent-memory-type");
    if (d.DestroyBuffer) d.DestroyBuffer(dev->device, buffer, nullptr);
    return;
  }
  VkMemoryAllocateInfo alloc_info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  alloc_info.allocationSize = req.size;
  alloc_info.memoryTypeIndex = type;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  if (d.AllocateMemory(dev->device, &alloc_info, nullptr, &memory) != VK_SUCCESS) {
    fail("allocate-memory-failed");
    if (d.DestroyBuffer) d.DestroyBuffer(dev->device, buffer, nullptr);
    return;
  }
  d.BindBufferMemory(dev->device, buffer, memory, 0);

  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  // Prefer the queue family the swapchain was created for. Resolving the
  // family from the vkGetDeviceQueue registry failed on the BXM run
  // (queueFamily=4294967295), which then created the command pool on family 0
  // while submitting to a queue from another family: invalid, and the submit
  // never signalled the fence. Info's family is authoritative for the image.
  uint32_t family = info.queue_family;
  if (family == UINT32_MAX || family == VK_QUEUE_FAMILY_IGNORED) {
    family = queue_family_for(dev, queue);
  }
  if (family == UINT32_MAX || family == VK_QUEUE_FAMILY_IGNORED) {
    std::lock_guard<std::mutex> lock(dev->queues_mutex);
    if (!dev->enabled_queue_families.empty()) family = dev->enabled_queue_families[0];
  }
  if (family == UINT32_MAX || family == VK_QUEUE_FAMILY_IGNORED) {
    family = find_queue_family(dev, queue);
  }
  reported_family = family;
  // Submit on a queue that provably belongs to `family`. The present queue
  // handle may belong to a different family when the swapchain uses CONCURRENT
  // sharing, so never assume it matches the pool.
  VkQueue dump_queue = queue;
  if (d.GetDeviceQueue) {
    VkQueue same_family = VK_NULL_HANDLE;
    d.GetDeviceQueue(dev->device, family, 0, &same_family);
    if (same_family) dump_queue = same_family;
  }
  pool_info.queueFamilyIndex = family;
  log_line('I', "DUMP frame=%llu begin family=%u format=%s %ux%u imageIndex=%u",
           static_cast<unsigned long long>(present_index), family,
           format_name(info.format).c_str(), width, height, image_index);

  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  const VkResult pool_res = d.CreateCommandPool(dev->device, &pool_info, nullptr, &pool);
  VkResult cb_res = VK_ERROR_INITIALIZATION_FAILED;
  VkResult fence_res = VK_ERROR_INITIALIZATION_FAILED;
  if (pool_res == VK_SUCCESS) {
    VkCommandBufferAllocateInfo cb_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cb_info.commandPool = pool;
    cb_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cb_info.commandBufferCount = 1;
    cb_res = d.AllocateCommandBuffers(dev->device, &cb_info, &cmd);
  }
  if (cb_res == VK_SUCCESS) {
    VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence_res = d.CreateFence(dev->device, &fence_info, nullptr, &fence);
  }
  if (pool_res != VK_SUCCESS) {
    fail("create-command-pool-failed:" + std::string(result_name(pool_res)) +
         ":family" + std::to_string(family));
  } else if (cb_res != VK_SUCCESS) {
    fail("allocate-command-buffer-failed:" + std::string(result_name(cb_res)));
  } else if (fence_res != VK_SUCCESS) {
    fail("create-fence-failed:" + std::string(result_name(fence_res)));
  }

  bool ok = false;
  bool submitted = false;
  bool gpu_done = false;
  if (pool_res == VK_SUCCESS && cb_res == VK_SUCCESS && fence_res == VK_SUCCESS) {
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    const VkResult begin_res = d.BeginCommandBuffer(cmd, &begin);
    if (begin_res != VK_SUCCESS) {
      fail("begin-command-buffer-failed:" + std::string(result_name(begin_res)));
    } else {
      VkImageMemoryBarrier to_copy{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
      to_copy.srcAccessMask = 0;
      to_copy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      to_copy.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
      to_copy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      to_copy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      to_copy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      to_copy.image = info.images[image_index];
      to_copy.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      d.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &to_copy);

      VkBufferImageCopy region{};
      region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.imageExtent = {width, height, 1};
      d.CmdCopyImageToBuffer(cmd, info.images[image_index],
                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);

      VkImageMemoryBarrier to_present = to_copy;
      to_present.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      to_present.dstAccessMask = 0;
      to_present.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
      d.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &to_present);

      const VkResult end_res = d.EndCommandBuffer(cmd);
      if (end_res != VK_SUCCESS) {
        fail("end-command-buffer-failed:" + std::string(result_name(end_res)));
      } else {
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        const VkResult submit_res = d.QueueSubmit(dump_queue, 1, &submit, fence);
        if (submit_res != VK_SUCCESS) {
          fail("queue-submit-failed:" + std::string(result_name(submit_res)));
        } else {
          submitted = true;
          const VkResult wait_res =
              d.WaitForFences(dev->device, 1, &fence, VK_TRUE, 2000000000ull);
          if (wait_res != VK_SUCCESS) {
            fail("fence-wait-failed:" + std::string(result_name(wait_res)));
          } else {
            gpu_done = true;
            void* mapped = nullptr;
            const VkResult map_res =
                d.MapMemory(dev->device, memory, 0, VK_WHOLE_SIZE, 0, &mapped);
            if (map_res != VK_SUCCESS || !mapped) {
              fail("map-memory-failed:" + std::string(result_name(map_res)));
            } else {
              const std::string path =
                  log_dir() + "/frame-" + std::to_string(present_index) + ".ppm";
              bool green_heavy = false;
              double avg[3] = {0, 0, 0};
              const bool bgra = info.format == VK_FORMAT_B8G8R8A8_UNORM ||
                                info.format == VK_FORMAT_B8G8R8A8_SRGB ||
                                info.format == VK_FORMAT_A8B8G8R8_UNORM_PACK32 ||
                                info.format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
              ok = write_ppm(path, static_cast<const uint8_t*>(mapped), width, height, bgra,
                             &green_heavy, avg);
              if (d.UnmapMemory) d.UnmapMemory(dev->device, memory);

              std::string fields;
              fields += "\"frame\":" + json_u64(present_index);
              fields += ",\"path\":" + json_string(path);
              fields += ",\"format\":" + json_string(format_name(info.format));
              fields += ",\"width\":" + json_u32(width);
              fields += ",\"height\":" + json_u32(height);
              fields += ",\"avgR\":" + json_u32(static_cast<uint32_t>(avg[0] + 0.5));
              fields += ",\"avgG\":" + json_u32(static_cast<uint32_t>(avg[1] + 0.5));
              fields += ",\"avgB\":" + json_u32(static_cast<uint32_t>(avg[2] + 0.5));
              fields += ",\"greenHeavy\":" + json_bool(green_heavy);
              fields += ",\"written\":" + json_bool(ok);
              fields += ",\"queueFamily\":" + json_u32(family);
              reported = true;
              log_event("dump", "frame", fields);
              log_line(ok ? 'I' : 'W', "DUMP frame=%llu %ux%u avgRGB=(%.0f,%.0f,%.0f) green=%d %s",
                       static_cast<unsigned long long>(present_index), width, height, avg[0],
                       avg[1], avg[2], green_heavy ? 1 : 0, path.c_str());
            }
          }
        }
      }
    }
  }

  if (!reported && !fail_emitted) fail("command-setup-submit-or-map-failed");

  if (submitted && !gpu_done) {
    // The fence never signalled. The GPU may still be reading the command
    // buffer and writing the host buffer, so destroying either here is a
    // use-after-free (observed as a hard freeze right after the timeout).
    // Leak them and stop dumping for the rest of the process.
    g_dump_disabled.store(true, std::memory_order_relaxed);
    log_line('W', "DUMP frame=%llu leaked fence/pool/memory/buffer after submit "
                  "timeout (safe: GPU may still be using them); further dumps disabled",
             static_cast<unsigned long long>(present_index));
    return;
  }

  if (fence && d.DestroyFence) d.DestroyFence(dev->device, fence, nullptr);
  if (pool && d.DestroyCommandPool) d.DestroyCommandPool(dev->device, pool, nullptr);
  if (d.UnmapMemory && memory) {
    // Unmap is already called on the success path; a second unmap is invalid,
    // so it is intentionally not repeated here.
  }
  if (d.FreeMemory) d.FreeMemory(dev->device, memory, nullptr);
  if (d.DestroyBuffer) d.DestroyBuffer(dev->device, buffer, nullptr);
}

}  // namespace

VkResult hook_queue_present(DeviceCtx* dev, VkQueue queue, const VkPresentInfoKHR* present_info) {
  if (!dev || !dev->down.QueuePresentKHR) return VK_ERROR_INITIALIZATION_FAILED;
  const uint64_t index = dev->presents.fetch_add(1, std::memory_order_relaxed) + 1;
  // The dump trigger uses a process-global counter: per-device counters made
  // "frame N" fire once per VkDevice (observed on device: same frame number
  // at very different times across DXVK's several devices).
  static std::atomic<uint64_t> g_global_presents{0};
  const uint64_t global_index = g_global_presents.fetch_add(1, std::memory_order_relaxed) + 1;

  const Quirks& q = quirks();
  if (!g_dump_disabled.load(std::memory_order_relaxed) &&
      should_dump_frame(q, global_index) && present_info &&
      present_info->swapchainCount > 0 && present_info->pSwapchains &&
      present_info->pImageIndices) {
    for (uint32_t i = 0; i < present_info->swapchainCount; ++i) {
      dump_swapchain_image(dev, queue, present_info->pSwapchains[i], present_info->pImageIndices[i],
                           global_index);
      break;  // one file per frame; the first swapchain is the visible one
    }
  }

  const VkResult result = dev->down.QueuePresentKHR(queue, present_info);

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"globalIndex\":" + json_u64(global_index);
    fields += ",\"swapchains\":" + json_u32(present_info ? present_info->swapchainCount : 0);
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("present", "frame", fields);
  }

  // M3: flush accumulated per-pipeline draw counters once per present.
  if (q.enabled && q.log_draws) flush_draw_stats();
  return result;
}

VkResult hook_create_swapchain(DeviceCtx* dev, const VkSwapchainCreateInfoKHR* ci,
                               const VkAllocationCallbacks* allocator, VkSwapchainKHR* swapchain) {
  if (!dev || !ci || !dev->down.CreateSwapchainKHR) return VK_ERROR_INITIALIZATION_FAILED;

  const Quirks& q = quirks();
  const VkSwapchainCreateInfoKHR* effective = ci;
  VkSwapchainCreateInfoKHR local{};
  bool present_mode_rewritten = false;

  if (q.enabled && q.present_mode_set) {
    std::vector<VkPresentModeKHR> modes;
    if (dev->inst && dev->inst->down.GetPhysicalDeviceSurfacePresentModesKHR && ci->surface) {
      uint32_t mode_count = 0;
      if (dev->inst->down.GetPhysicalDeviceSurfacePresentModesKHR(dev->physical, ci->surface,
                                                                  &mode_count, nullptr) == VK_SUCCESS &&
          mode_count > 0) {
        modes.resize(mode_count);
        if (dev->inst->down.GetPhysicalDeviceSurfacePresentModesKHR(
                dev->physical, ci->surface, &mode_count, modes.data()) != VK_SUCCESS) {
          modes.clear();
        } else {
          modes.resize(mode_count);
        }
      }
    }
    const VkPresentModeKHR chosen =
        choose_present_mode(ci->presentMode, modes.data(), static_cast<uint32_t>(modes.size()),
                            &present_mode_rewritten);
    if (present_mode_rewritten) {
      local = *ci;
      local.presentMode = chosen;
      effective = &local;
    }
  }

  // M2 frame dump needs TRANSFER_SRC on the swapchain. Only request it when the
  // surface and the format both allow it; otherwise leave the application's
  // creation info untouched.
  bool transfer_added = false;
  if (q.enabled && q.dump_frame != 0 && q.dump_add_transfer &&
      (ci->imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) == 0 && dev->inst) {
    bool supported = true;
    if (dev->inst->down.GetPhysicalDeviceSurfaceCapabilitiesKHR && ci->surface) {
      VkSurfaceCapabilitiesKHR caps{};
      if (dev->inst->down.GetPhysicalDeviceSurfaceCapabilitiesKHR(dev->physical, ci->surface,
                                                                  &caps) == VK_SUCCESS) {
        supported = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
      }
    }
    if (supported && dev->inst->down.GetPhysicalDeviceFormatProperties) {
      VkFormatProperties props{};
      dev->inst->down.GetPhysicalDeviceFormatProperties(dev->physical, ci->imageFormat, &props);
      supported = (props.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) != 0;
    }
    if (supported) {
      if (effective != &local) {
        local = *ci;
        effective = &local;
      }
      local.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
      transfer_added = true;
    }
  }

  const VkResult result = dev->down.CreateSwapchainKHR(dev->device, effective, allocator, swapchain);

  if (result == VK_SUCCESS && swapchain && q.enabled && q.dump_frame != 0) {
    bool registered = false;
    if (dev->down.GetSwapchainImagesKHR) {
      uint32_t image_count = 0;
      if (dev->down.GetSwapchainImagesKHR(dev->device, *swapchain, &image_count, nullptr) ==
              VK_SUCCESS &&
          image_count > 0) {
        std::vector<VkImage> images(image_count);
        if (dev->down.GetSwapchainImagesKHR(dev->device, *swapchain, &image_count,
                                            images.data()) == VK_SUCCESS) {
          images.resize(image_count);
          std::lock_guard<std::mutex> lock(g_swapchain_mutex);
          SwapchainInfo info;
          info.format = ci->imageFormat;
          info.extent = ci->imageExtent;
          info.usage = effective->imageUsage;
          info.queue_family =
              (ci->queueFamilyIndexCount > 0 && ci->pQueueFamilyIndices)
                  ? ci->pQueueFamilyIndices[0]
                  : static_cast<uint32_t>(VK_QUEUE_FAMILY_IGNORED);
          info.images = images;
          g_swapchains[*swapchain] = info;
          g_last_swapchain = info;
          g_has_last_swapchain = true;
          registered = true;
        }
      }
    }
    if (!registered && log_enabled()) {
      std::string fields;
      fields += "\"reason\":\"swapchain-registration-failed\"";
      fields += ",\"format\":" + json_string(format_name(ci->imageFormat));
      log_event("dump", "failed", fields);
      log_line('W', "DUMP swapchain registration failed for format %s",
               format_name(ci->imageFormat).c_str());
    }
  }

  if (log_enabled()) {
    std::string fields;
    fields += "\"format\":" + json_string(format_name(ci->imageFormat));
    fields += ",\"colorSpace\":" + json_string(color_space_name(ci->imageColorSpace));
    fields += ",\"extent\":{\"width\":" + json_u32(ci->imageExtent.width) +
              ",\"height\":" + json_u32(ci->imageExtent.height) + "}";
    fields += ",\"imageArrayLayers\":" + json_u32(ci->imageArrayLayers);
    fields += ",\"imageUsage\":" + image_usage_array(ci->imageUsage);
    fields += ",\"imageSharingMode\":" + json_string(sharing_mode_name(ci->imageSharingMode));
    fields += ",\"preTransform\":" + json_u32(ci->preTransform);
    fields += ",\"compositeAlpha\":" + json_u32(ci->compositeAlpha);
    fields += ",\"presentMode\":" + json_string(present_mode_name(effective->presentMode));
    fields += ",\"requestedPresentMode\":" + json_string(present_mode_name(ci->presentMode));
    fields += ",\"presentModeRewritten\":" + json_bool(present_mode_rewritten);
    fields += ",\"transferSrcAdded\":" + json_bool(transfer_added);
    fields += ",\"effectiveUsage\":" + image_usage_array(effective->imageUsage);
    fields += ",\"clipped\":" + json_bool(ci->clipped);
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("swapchain", "create", fields);
    log_line('I', "SWAPCHAIN format=%s colorSpace=%s presentMode=%s%s %ux%u result=%s",
             format_name(ci->imageFormat).c_str(), color_space_name(ci->imageColorSpace).c_str(),
             present_mode_name(effective->presentMode).c_str(),
             present_mode_rewritten ? " (rewritten)" : "", ci->imageExtent.width,
             ci->imageExtent.height, result_name(result).c_str());
    if (present_mode_rewritten) {
      log_line('W', "QUIRK present-mode %s -> %s", present_mode_name(ci->presentMode).c_str(),
               present_mode_name(effective->presentMode).c_str());
    }
  }
  return result;
}

VkResult hook_allocate_memory(DeviceCtx* dev, const VkMemoryAllocateInfo* ci,
                              const VkAllocationCallbacks* allocator, VkDeviceMemory* memory) {
  if (!dev || !ci || !dev->down.AllocateMemory) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.AllocateMemory(dev->device, ci, allocator, memory);
  dev->allocations.fetch_add(1, std::memory_order_relaxed);
  if (result == VK_SUCCESS && memory && *memory) {
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    g_memory_types[*memory] = ci->memoryTypeIndex;
  }

  if (log_enabled()) {
    std::string fields;
    fields += "\"size\":" + json_u64(ci->allocationSize);
    fields += ",\"memoryTypeIndex\":" + json_u32(ci->memoryTypeIndex);
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("memory", "allocate", fields);
  }
  return result;
}

void hook_free_memory(DeviceCtx* dev, VkDeviceMemory memory, const VkAllocationCallbacks* allocator) {
  {
    std::lock_guard<std::mutex> lock(g_buffer_mutex);
    g_memory_types.erase(memory);
    g_mapped_ranges.erase(memory);
  }
  if (dev && dev->down.FreeMemory) dev->down.FreeMemory(dev->device, memory, allocator);
}

void hook_destroy_swapchain(DeviceCtx* dev, VkSwapchainKHR swapchain,
                            const VkAllocationCallbacks* allocator) {
  {
    std::lock_guard<std::mutex> lock(g_swapchain_mutex);
    g_swapchains.erase(swapchain);
  }
  if (dev && dev->down.DestroySwapchainKHR) {
    dev->down.DestroySwapchainKHR(dev->device, swapchain, allocator);
  }
}

void hook_on_device_destroy(DeviceCtx* dev) {
  (void)dev;
  // Intentionally do not clear g_swapchains here. DXVK creates and destroys
  // several VkDevices during startup; clearing the whole registry on any
  // device destroy made frame dumps fail with "swapchain-not-registered"
  // even though the visible swapchain was alive on another device.
  // Individual swapchains are removed in hook_destroy_swapchain, and Vulkan
  // validity rules require a device's swapchains to be destroyed before
  // the device itself.
}

}  // namespace pvrmine
