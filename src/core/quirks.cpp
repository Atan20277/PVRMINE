#include "core/quirks.h"

#include "common/log.h"

#include <cstdio>
#include <cstring>

namespace pvrmine {
namespace {

std::string describe(const char* name, uint64_t before, uint64_t after) {
  char buf[160];
  std::snprintf(buf, sizeof(buf), "%s: %llu -> %llu", name,
                static_cast<unsigned long long>(before),
                static_cast<unsigned long long>(after));
  return buf;
}

void clamp_u32(uint32_t& value, uint32_t cap, const char* name,
               std::vector<std::string>* changes) {
  if (value <= cap) return;
  const uint32_t before = value;
  value = cap;
  if (changes) changes->push_back(describe(name, before, cap));
}

void clamp_size(VkDeviceSize& value, VkDeviceSize cap, const char* name,
                std::vector<std::string>* changes) {
  if (value <= cap) return;
  const VkDeviceSize before = value;
  value = cap;
  if (changes) changes->push_back(describe(name, before, cap));
}

}  // namespace

void clamp_device_limits(VkPhysicalDeviceLimits& limits, std::vector<std::string>* changes) {
  clamp_u32(limits.maxPerStageDescriptorSamplers, kMaxDescriptorCount,
            "maxPerStageDescriptorSamplers", changes);
  clamp_u32(limits.maxPerStageDescriptorUniformBuffers, kMaxDescriptorCount,
            "maxPerStageDescriptorUniformBuffers", changes);
  clamp_u32(limits.maxPerStageDescriptorStorageBuffers, kMaxDescriptorCount,
            "maxPerStageDescriptorStorageBuffers", changes);
  clamp_u32(limits.maxPerStageDescriptorSampledImages, kMaxDescriptorCount,
            "maxPerStageDescriptorSampledImages", changes);
  clamp_u32(limits.maxPerStageDescriptorStorageImages, kMaxDescriptorCount,
            "maxPerStageDescriptorStorageImages", changes);
  clamp_u32(limits.maxPerStageResources, kMaxDescriptorCount, "maxPerStageResources", changes);

  clamp_u32(limits.maxDescriptorSetSamplers, kMaxDescriptorCount, "maxDescriptorSetSamplers",
            changes);
  clamp_u32(limits.maxDescriptorSetUniformBuffers, kMaxDescriptorCount,
            "maxDescriptorSetUniformBuffers", changes);
  clamp_u32(limits.maxDescriptorSetUniformBuffersDynamic, kMaxDescriptorCount,
            "maxDescriptorSetUniformBuffersDynamic", changes);
  clamp_u32(limits.maxDescriptorSetStorageBuffers, kMaxDescriptorCount,
            "maxDescriptorSetStorageBuffers", changes);
  clamp_u32(limits.maxDescriptorSetStorageBuffersDynamic, kMaxDescriptorCount,
            "maxDescriptorSetStorageBuffersDynamic", changes);
  clamp_u32(limits.maxDescriptorSetSampledImages, kMaxDescriptorCount,
            "maxDescriptorSetSampledImages", changes);
  clamp_u32(limits.maxDescriptorSetStorageImages, kMaxDescriptorCount,
            "maxDescriptorSetStorageImages", changes);

  clamp_u32(limits.maxStorageBufferRange, static_cast<uint32_t>(kMaxBufferRange),
            "maxStorageBufferRange", changes);
  clamp_u32(limits.maxUniformBufferRange, static_cast<uint32_t>(kMaxBufferRange),
            "maxUniformBufferRange", changes);
}

void clamp_maintenance3(VkPhysicalDeviceMaintenance3Properties& props,
                        std::vector<std::string>* changes) {
  clamp_size(props.maxMemoryAllocationSize, kMaxMemoryAllocationSize, "maxMemoryAllocationSize",
             changes);
}

bool synthesize_device_extension(const char* name) {
  if (!name) return false;
  const Quirks& q = quirks();
  if (!q.enabled || !q.memory_budget) return false;
  return std::strcmp(name, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0;
}

std::vector<VkExtensionProperties> synthetic_device_extensions() {
  std::vector<VkExtensionProperties> out;
  if (!quirks().enabled || !quirks().memory_budget) return out;
  VkExtensionProperties entry{};
  std::snprintf(entry.extensionName, sizeof(entry.extensionName), "%s",
                VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
  entry.specVersion = VK_EXT_MEMORY_BUDGET_SPEC_VERSION;
  out.push_back(entry);
  return out;
}

const VkDeviceCreateInfo* filter_synthetic_device_extensions(const VkDeviceCreateInfo* create_info,
                                                             DeviceCreateInfoFilter* storage) {
  if (!create_info || !storage) return create_info;
  const Quirks& q = quirks();
  if (!q.enabled || !q.memory_budget) return create_info;

  storage->names.clear();
  storage->names.reserve(create_info->enabledExtensionCount);
  bool removed = false;
  for (uint32_t i = 0; i < create_info->enabledExtensionCount; ++i) {
    const char* name =
        create_info->ppEnabledExtensionNames ? create_info->ppEnabledExtensionNames[i] : nullptr;
    if (name && synthesize_device_extension(name)) {
      removed = true;
      continue;
    }
    storage->names.push_back(name);
  }
  if (!removed) return create_info;

  storage->info = *create_info;
  storage->info.enabledExtensionCount = static_cast<uint32_t>(storage->names.size());
  storage->info.ppEnabledExtensionNames =
      storage->names.empty() ? nullptr : storage->names.data();
  storage->changed = true;
  return &storage->info;
}

VkPresentModeKHR choose_present_mode(VkPresentModeKHR requested, const VkPresentModeKHR* available,
                                     uint32_t count, bool* rewritten) {
  if (rewritten) *rewritten = false;
  const Quirks& q = quirks();
  if (!q.enabled || !q.present_mode_set) return requested;
  const VkPresentModeKHR wanted = q.present_mode;
  if (wanted == requested) return requested;

  // Without a trustworthy surface list, do not risk an unsupported mode.
  if (!available || count == 0) return requested;

  for (uint32_t i = 0; i < count; ++i) {
    if (available[i] == wanted) {
      if (rewritten) *rewritten = true;
      return wanted;
    }
  }
  // Fall back to FIFO, which every Android surface is required to expose.
  for (uint32_t i = 0; i < count; ++i) {
    if (available[i] == VK_PRESENT_MODE_FIFO_KHR) {
      if (rewritten && requested != VK_PRESENT_MODE_FIFO_KHR) *rewritten = true;
      return VK_PRESENT_MODE_FIFO_KHR;
    }
  }
  return requested;
}

namespace {

bool equals_ignore_case(const std::string& a, const char* b) {
  if (!b) return false;
  size_t i = 0;
  for (; i < a.size() && b[i]; ++i) {
    char x = a[i];
    char y = b[i];
    if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
    if (x != y) return false;
  }
  return i == a.size() && b[i] == '\0';
}

VkFormat srgb_variant(VkFormat format) {
  switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_SRGB;
    case VK_FORMAT_B8G8R8A8_SRGB: return VK_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_SRGB;
    case VK_FORMAT_R8G8B8A8_SRGB: return VK_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32: return VK_FORMAT_A8B8G8R8_SRGB_PACK32;
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32: return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
    default: return format;
  }
}

}  // namespace

bool parse_format_name(const char* text, VkFormat* out) {
  if (!text || !*text || !out) return false;
  std::string name(text);
  // Accept the exact Vulkan enum name as well as a few short aliases.
  if (name.rfind("VK_FORMAT_", 0) != 0) {
    static const struct {
      const char* alias;
      VkFormat format;
    } kAliases[] = {
        {"bgra8", VK_FORMAT_B8G8R8A8_UNORM},
        {"bgra8_unorm", VK_FORMAT_B8G8R8A8_UNORM},
        {"bgra8_srgb", VK_FORMAT_B8G8R8A8_SRGB},
        {"rgba8", VK_FORMAT_R8G8B8A8_UNORM},
        {"rgba8_unorm", VK_FORMAT_R8G8B8A8_UNORM},
        {"rgba8_srgb", VK_FORMAT_R8G8B8A8_SRGB},
        {"argb8", VK_FORMAT_A8B8G8R8_UNORM_PACK32},
        {"argb8_srgb", VK_FORMAT_A8B8G8R8_SRGB_PACK32},
        {"a2b10g10r10", VK_FORMAT_A2B10G10R10_UNORM_PACK32},
        {"rgb10a2", VK_FORMAT_A2B10G10R10_UNORM_PACK32},
        {"b10g11r11", VK_FORMAT_B10G11R11_UFLOAT_PACK32},
        {"r11g11b10", VK_FORMAT_B10G11R11_UFLOAT_PACK32},
        {"rgba16f", VK_FORMAT_R16G16B16A16_SFLOAT},
        {"rgba32f", VK_FORMAT_R32G32B32A32_SFLOAT},
    };
    for (const auto& entry : kAliases) {
      if (equals_ignore_case(name, entry.alias)) {
        *out = entry.format;
        return true;
      }
    }
    return false;
  }

  static const struct {
    const char* name;
    VkFormat format;
  } kFormats[] = {
      {"VK_FORMAT_B8G8R8A8_UNORM", VK_FORMAT_B8G8R8A8_UNORM},
      {"VK_FORMAT_B8G8R8A8_SRGB", VK_FORMAT_B8G8R8A8_SRGB},
      {"VK_FORMAT_R8G8B8A8_UNORM", VK_FORMAT_R8G8B8A8_UNORM},
      {"VK_FORMAT_R8G8B8A8_SRGB", VK_FORMAT_R8G8B8A8_SRGB},
      {"VK_FORMAT_A8B8G8R8_UNORM_PACK32", VK_FORMAT_A8B8G8R8_UNORM_PACK32},
      {"VK_FORMAT_A8B8G8R8_SRGB_PACK32", VK_FORMAT_A8B8G8R8_SRGB_PACK32},
      {"VK_FORMAT_A2B10G10R10_UNORM_PACK32", VK_FORMAT_A2B10G10R10_UNORM_PACK32},
      {"VK_FORMAT_B10G11R11_UFLOAT_PACK32", VK_FORMAT_B10G11R11_UFLOAT_PACK32},
      {"VK_FORMAT_R16G16B16A16_SFLOAT", VK_FORMAT_R16G16B16A16_SFLOAT},
      {"VK_FORMAT_R32G32B32A32_SFLOAT", VK_FORMAT_R32G32B32A32_SFLOAT},
  };
  for (const auto& entry : kFormats) {
    if (name == entry.name) {
      *out = entry.format;
      return true;
    }
  }
  return false;
}

bool parse_swizzle(const char* text, uint8_t out[4]) {
  if (!text || !out) return false;
  uint8_t comp[4] = {0, 1, 2, 3};
  size_t n = 0;
  for (const char* p = text; *p; ++p) {
    if (*p == ' ' || *p == '\t' || *p == ',' || *p == '-') continue;
    if (n >= 4) return false;
    switch (*p) {
      case 'r': case 'R': comp[n++] = 0; break;
      case 'g': case 'G': comp[n++] = 1; break;
      case 'b': case 'B': comp[n++] = 2; break;
      case 'a': case 'A': comp[n++] = 3; break;
      case '1': comp[n++] = 4; break;  // constant 1.0
      case '0': comp[n++] = 5; break;  // constant 0.0
      default: return false;
    }
  }
  if (n != 3 && n != 4) return false;
  out[0] = comp[0];
  out[1] = comp[1];
  out[2] = comp[2];
  out[3] = (n == 4) ? comp[3] : 3;
  return true;
}

bool surface_format_is_preferred(const Quirks& q, VkFormat format) {
  if (!q.enabled || !q.surface_format_set) return false;
  if (format == q.surface_format) return true;
  return format == srgb_variant(q.surface_format);
}

bool keep_surface_format(const Quirks& q, VkFormat format) {
  if (!q.enabled || !q.surface_format_set || !q.surface_format_hide) return true;
  // The "format is undefined, pick anything" sentinel is replaced by the hook.
  if (format == VK_FORMAT_UNDEFINED) return true;
  return surface_format_is_preferred(q, format);
}

bool is_extension_masked(const Quirks& q, const char* name) {
  if (!q.enabled || !name) return false;
  for (const auto& masked : q.mask_extensions) {
    if (masked == name) return true;
  }
  return false;
}

bool is_feature_masked(const Quirks& q, const char* name) {
  if (!q.enabled || !name) return false;
  for (const auto& masked : q.mask_features) {
    if (masked == name) return true;
  }
  return false;
}

bool parse_u32_list(const char* text, std::vector<uint32_t>* out) {
  if (!out) return false;
  out->clear();
  if (!text) return false;
  const char* p = text;
  while (*p) {
    while (*p == ' ' || *p == '\t' || *p == ',') ++p;
    if (!*p) break;
    char* end = nullptr;
    const unsigned long value = std::strtoul(p, &end, 10);
    if (end == p) break;
    if (value > 0 && value <= 0xfffffffful) out->push_back(static_cast<uint32_t>(value));
    p = end;
  }
  return !out->empty();
}

bool should_dump_frame(const Quirks& q, uint64_t present_index) {
  if (!q.enabled) return false;
  if (!q.dump_frames.empty()) {
    for (uint32_t frame : q.dump_frames) {
      if (frame == present_index) return true;
    }
    return false;
  }
  return q.dump_frame != 0 && q.dump_frame == present_index;
}

}  // namespace pvrmine
