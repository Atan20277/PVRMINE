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
  if (!q.enabled || !q.mask_bda) return;

  bool masked = false;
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
  if (dev && dev->down.DestroyShaderModule) {
    dev->down.DestroyShaderModule(dev->device, module, allocator);
  }
}

void hook_cmd_pipeline_barrier(DeviceCtx* dev, VkCommandBuffer cmd, VkPipelineStageFlags src_stage,
                               VkPipelineStageFlags dst_stage, VkDependencyFlags dependency_flags,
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
  std::vector<VkImage> images;
};

std::mutex g_swapchain_mutex;
std::unordered_map<VkSwapchainKHR, SwapchainInfo> g_swapchains;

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
  auto fail = [&](const std::string& reason) {
    std::string fields;
    fields += "\"frame\":" + json_u64(present_index);
    fields += ",\"reason\":" + json_string(reason);
    log_event("dump", "failed", fields);
    log_line('W', "DUMP frame=%llu failed: %s", static_cast<unsigned long long>(present_index),
             reason.c_str());
  };

  SwapchainInfo info;
  {
    std::lock_guard<std::mutex> lock(g_swapchain_mutex);
    auto it = g_swapchains.find(swapchain);
    if (it == g_swapchains.end()) {
      fail("swapchain-not-registered");
      return;
    }
    info = it->second;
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
  pool_info.queueFamilyIndex = find_queue_family(dev, queue);
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  const bool created =
      d.CreateCommandPool(dev->device, &pool_info, nullptr, &pool) == VK_SUCCESS &&
      [&] {
        VkCommandBufferAllocateInfo cb_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cb_info.commandPool = pool;
        cb_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cb_info.commandBufferCount = 1;
        return d.AllocateCommandBuffers(dev->device, &cb_info, &cmd) == VK_SUCCESS;
      }() &&
      [&] {
        VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        return d.CreateFence(dev->device, &fence_info, nullptr, &fence) == VK_SUCCESS;
      }();

  bool ok = false;
  bool reported = false;
  if (created && cmd) {
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (d.BeginCommandBuffer(cmd, &begin) == VK_SUCCESS) {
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

      if (d.EndCommandBuffer(cmd) == VK_SUCCESS) {
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        if (d.QueueSubmit(queue, 1, &submit, fence) == VK_SUCCESS &&
            d.WaitForFences(dev->device, 1, &fence, VK_TRUE, 2000000000ull) == VK_SUCCESS) {
          void* mapped = nullptr;
          if (d.MapMemory(dev->device, memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS &&
              mapped) {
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
            reported = true;
            log_event("dump", "frame", fields);
            log_line(ok ? 'I' : 'W', "DUMP frame=%llu %ux%u avgRGB=(%.0f,%.0f,%.0f) green=%d %s",
                     static_cast<unsigned long long>(present_index), width, height, avg[0],
                     avg[1], avg[2], green_heavy ? 1 : 0, path.c_str());
          }
        } else {
          log_line('W', "DUMP frame=%llu submit/fence failed",
                   static_cast<unsigned long long>(present_index));
        }
      }
    }
  }

  if (!reported) fail("command-setup-submit-or-map-failed");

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

  const Quirks& q = quirks();
  if (q.enabled && q.dump_frame != 0 && index == q.dump_frame && present_info &&
      present_info->swapchainCount > 0 && present_info->pSwapchains &&
      present_info->pImageIndices) {
    for (uint32_t i = 0; i < present_info->swapchainCount; ++i) {
      dump_swapchain_image(dev, queue, present_info->pSwapchains[i], present_info->pImageIndices[i],
                           index);
      break;  // one file per frame; the first swapchain is the visible one
    }
  }

  const VkResult result = dev->down.QueuePresentKHR(queue, present_info);

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"swapchains\":" + json_u32(present_info ? present_info->swapchainCount : 0);
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("present", "frame", fields);
  }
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
          info.images = std::move(images);
          g_swapchains[*swapchain] = std::move(info);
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
  std::lock_guard<std::mutex> lock(g_swapchain_mutex);
  g_swapchains.clear();
}

}  // namespace pvrmine
