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

}  // namespace pvrmine
