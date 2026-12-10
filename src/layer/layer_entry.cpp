// PVRMINE Vulkan layer entry point.
//
// The Android loader does not read JSON manifests. It dlopen()s
// libVkLayer_pvrmine.so, calls vkNegotiateLoaderLayerInterfaceVersion and then
// dispatches through the returned vkGetInstanceProcAddr/vkGetDeviceProcAddr.
// Everything below is plain loader-layer glue; all inspection lives in
// src/core.

#include "vulkan/vulkan.h"
#include "vulkan/vk_layer.h"

#include "common/log.h"
#include "core/baseline.h"
#include "core/context.h"
#include "core/hooks.h"

#include <cstdlib>
#include <cstring>
#include <new>

using namespace pvrmine;

#define PVRMINE_EXPORT extern "C" __attribute__((visibility("default")))

namespace {

PFN_vkGetInstanceProcAddr g_next_gipa = nullptr;

}  // namespace

// ---------------------------------------------------------------------------
// forward declarations of the entry points we export (C linkage)
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance*);
PVRMINE_EXPORT void VKAPI_CALL vkDestroyInstance(VkInstance, const VkAllocationCallbacks*);
PVRMINE_EXPORT VkResult VKAPI_CALL vkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice*);
PVRMINE_EXPORT void VKAPI_CALL vkDestroyDevice(VkDevice, const VkAllocationCallbacks*);
PVRMINE_EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance, const char*);
PVRMINE_EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice, const char*);
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface*);
VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceProperties(VkPhysicalDevice, VkPhysicalDeviceProperties*);
VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceProperties2(VkPhysicalDevice, VkPhysicalDeviceProperties2*);
VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2*);
VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2*);
VKAPI_ATTR VkResult VKAPI_CALL layer_EnumerateDeviceExtensionProperties(VkPhysicalDevice, const char*, uint32_t*, VkExtensionProperties*);
VKAPI_ATTR VkResult VKAPI_CALL layer_GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t*, VkSurfaceFormatKHR*);
VKAPI_ATTR VkResult VKAPI_CALL layer_GetPhysicalDeviceSurfaceFormats2KHR(VkPhysicalDevice, const VkPhysicalDeviceSurfaceInfo2KHR*, uint32_t*, VkSurfaceFormat2KHR*);

namespace {

VKAPI_ATTR VkResult VKAPI_CALL layer_CreateImage(VkDevice, const VkImageCreateInfo*, const VkAllocationCallbacks*, VkImage*);
VKAPI_ATTR void VKAPI_CALL layer_DestroyImage(VkDevice, VkImage, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateShaderModule(VkDevice, const VkShaderModuleCreateInfo*, const VkAllocationCallbacks*, VkShaderModule*);
VKAPI_ATTR void VKAPI_CALL layer_DestroyShaderModule(VkDevice, VkShaderModule, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL layer_CmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t, const VkMemoryBarrier*, uint32_t, const VkBufferMemoryBarrier*, uint32_t, const VkImageMemoryBarrier*);
VKAPI_ATTR void VKAPI_CALL layer_CmdPipelineBarrier2(VkCommandBuffer, const VkDependencyInfo*);
VKAPI_ATTR VkResult VKAPI_CALL layer_QueueSubmit(VkQueue, uint32_t, const VkSubmitInfo*, VkFence);
VKAPI_ATTR VkResult VKAPI_CALL layer_QueueSubmit2(VkQueue, uint32_t, const VkSubmitInfo2*, VkFence);
VKAPI_ATTR VkResult VKAPI_CALL layer_QueuePresentKHR(VkQueue, const VkPresentInfoKHR*);
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR*, const VkAllocationCallbacks*, VkSwapchainKHR*);
VKAPI_ATTR void VKAPI_CALL layer_DestroySwapchainKHR(VkDevice, VkSwapchainKHR, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateGraphicsPipelines(VkDevice, VkPipelineCache, uint32_t, const VkGraphicsPipelineCreateInfo*, const VkAllocationCallbacks*, VkPipeline*);
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateComputePipelines(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo*, const VkAllocationCallbacks*, VkPipeline*);
VKAPI_ATTR void VKAPI_CALL layer_DestroyPipeline(VkDevice, VkPipeline, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL layer_CmdBindPipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline);
VKAPI_ATTR void VKAPI_CALL layer_CmdDraw(VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndexed(VkCommandBuffer, uint32_t, uint32_t, uint32_t, int32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndirect(VkCommandBuffer, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndexedIndirect(VkCommandBuffer, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL layer_CmdDispatch(VkCommandBuffer, uint32_t, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL layer_CmdBindDescriptorSets(VkCommandBuffer, VkPipelineBindPoint, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet*, uint32_t, const uint32_t*);
VKAPI_ATTR void VKAPI_CALL layer_CmdPushConstants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, uint32_t, uint32_t, const void*);
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateSampler(VkDevice, const VkSamplerCreateInfo*, const VkAllocationCallbacks*, VkSampler*);
VKAPI_ATTR void VKAPI_CALL layer_GetDeviceQueue(VkDevice, uint32_t, uint32_t, VkQueue*);
VKAPI_ATTR void VKAPI_CALL layer_GetDeviceQueue2(VkDevice, const VkDeviceQueueInfo2*, VkQueue*);
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateImageView(VkDevice, const VkImageViewCreateInfo*, const VkAllocationCallbacks*, VkImageView*);
VKAPI_ATTR void VKAPI_CALL layer_DestroyImageView(VkDevice, VkImageView, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL layer_CmdBindVertexBuffers(VkCommandBuffer, uint32_t, uint32_t, const VkBuffer*, const VkDeviceSize*);
VKAPI_ATTR void VKAPI_CALL layer_CmdBindVertexBuffers2(VkCommandBuffer, uint32_t, uint32_t, const VkBuffer*, const VkDeviceSize*, const VkDeviceSize*, const VkDeviceSize*);
VKAPI_ATTR void VKAPI_CALL layer_CmdBindIndexBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkIndexType);
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndirectCount(VkCommandBuffer, VkBuffer, VkDeviceSize, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndexedIndirectCount(VkCommandBuffer, VkBuffer, VkDeviceSize, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateBuffer(VkDevice, const VkBufferCreateInfo*, const VkAllocationCallbacks*, VkBuffer*);
VKAPI_ATTR void VKAPI_CALL layer_DestroyBuffer(VkDevice, VkBuffer, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL layer_BindBufferMemory(VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize);
VKAPI_ATTR VkResult VKAPI_CALL layer_MapMemory(VkDevice, VkDeviceMemory, VkDeviceSize, VkDeviceSize, VkMemoryMapFlags, void**);
VKAPI_ATTR void VKAPI_CALL layer_UnmapMemory(VkDevice, VkDeviceMemory);
VKAPI_ATTR void VKAPI_CALL layer_UpdateDescriptorSets(VkDevice, uint32_t, const VkWriteDescriptorSet*, uint32_t, const VkCopyDescriptorSet*);
VKAPI_ATTR VkResult VKAPI_CALL layer_AllocateMemory(VkDevice, const VkMemoryAllocateInfo*, const VkAllocationCallbacks*, VkDeviceMemory*);
VKAPI_ATTR void VKAPI_CALL layer_FreeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*);

struct NameEntry {
  const char* name;
  PFN_vkVoidFunction fn;
};

const NameEntry kInstanceEntries[] = {
    {"vkCreateInstance", reinterpret_cast<PFN_vkVoidFunction>(vkCreateInstance)},
    {"vkDestroyInstance", reinterpret_cast<PFN_vkVoidFunction>(vkDestroyInstance)},
    {"vkCreateDevice", reinterpret_cast<PFN_vkVoidFunction>(vkCreateDevice)},
    {"vkGetInstanceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(vkGetInstanceProcAddr)},
    {"vkGetDeviceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(vkGetDeviceProcAddr)},
    {"vkGetPhysicalDeviceProperties",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceProperties)},
    {"vkGetPhysicalDeviceProperties2",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceProperties2)},
    {"vkGetPhysicalDeviceProperties2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceProperties2)},
    {"vkGetPhysicalDeviceFeatures2",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceFeatures2)},
    {"vkGetPhysicalDeviceFeatures2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceFeatures2)},
    {"vkGetPhysicalDeviceMemoryProperties2",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceMemoryProperties2)},
    {"vkGetPhysicalDeviceMemoryProperties2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceMemoryProperties2)},
    {"vkEnumerateDeviceExtensionProperties",
     reinterpret_cast<PFN_vkVoidFunction>(layer_EnumerateDeviceExtensionProperties)},
    {"vkGetPhysicalDeviceSurfaceFormatsKHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceSurfaceFormatsKHR)},
    {"vkGetPhysicalDeviceSurfaceFormats2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceSurfaceFormats2KHR)},
};

const NameEntry kPhysicalDeviceEntries[] = {
    {"vkGetPhysicalDeviceProperties",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceProperties)},
    {"vkGetPhysicalDeviceProperties2",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceProperties2)},
    {"vkGetPhysicalDeviceProperties2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceProperties2)},
    {"vkGetPhysicalDeviceFeatures2",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceFeatures2)},
    {"vkGetPhysicalDeviceFeatures2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceFeatures2)},
    {"vkGetPhysicalDeviceMemoryProperties2",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceMemoryProperties2)},
    {"vkGetPhysicalDeviceMemoryProperties2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceMemoryProperties2)},
    {"vkEnumerateDeviceExtensionProperties",
     reinterpret_cast<PFN_vkVoidFunction>(layer_EnumerateDeviceExtensionProperties)},
    {"vkGetPhysicalDeviceSurfaceFormatsKHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceSurfaceFormatsKHR)},
    {"vkGetPhysicalDeviceSurfaceFormats2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_GetPhysicalDeviceSurfaceFormats2KHR)},
};

const NameEntry kDeviceEntries[] = {
    {"vkDestroyDevice", reinterpret_cast<PFN_vkVoidFunction>(vkDestroyDevice)},
    {"vkCreateImage", reinterpret_cast<PFN_vkVoidFunction>(layer_CreateImage)},
    {"vkDestroyImage", reinterpret_cast<PFN_vkVoidFunction>(layer_DestroyImage)},
    {"vkCreateShaderModule", reinterpret_cast<PFN_vkVoidFunction>(layer_CreateShaderModule)},
    {"vkDestroyShaderModule", reinterpret_cast<PFN_vkVoidFunction>(layer_DestroyShaderModule)},
    {"vkCmdPipelineBarrier", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdPipelineBarrier)},
    {"vkCmdPipelineBarrier2", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdPipelineBarrier2)},
    {"vkCmdPipelineBarrier2KHR", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdPipelineBarrier2)},
    {"vkQueueSubmit", reinterpret_cast<PFN_vkVoidFunction>(layer_QueueSubmit)},
    {"vkQueueSubmit2", reinterpret_cast<PFN_vkVoidFunction>(layer_QueueSubmit2)},
    {"vkQueueSubmit2KHR", reinterpret_cast<PFN_vkVoidFunction>(layer_QueueSubmit2)},
    {"vkQueuePresentKHR", reinterpret_cast<PFN_vkVoidFunction>(layer_QueuePresentKHR)},
    {"vkCreateSwapchainKHR", reinterpret_cast<PFN_vkVoidFunction>(layer_CreateSwapchainKHR)},
    {"vkDestroySwapchainKHR", reinterpret_cast<PFN_vkVoidFunction>(layer_DestroySwapchainKHR)},
    {"vkCreateGraphicsPipelines",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CreateGraphicsPipelines)},
    {"vkCreateComputePipelines",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CreateComputePipelines)},
    {"vkDestroyPipeline", reinterpret_cast<PFN_vkVoidFunction>(layer_DestroyPipeline)},
    {"vkCmdBindPipeline", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdBindPipeline)},
    {"vkCmdDraw", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDraw)},
    {"vkCmdDrawIndexed", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDrawIndexed)},
    {"vkCmdDrawIndirect", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDrawIndirect)},
    {"vkCmdDrawIndexedIndirect",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDrawIndexedIndirect)},
    {"vkCmdDispatch", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDispatch)},
    {"vkCmdBindDescriptorSets",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdBindDescriptorSets)},
    {"vkCmdPushConstants", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdPushConstants)},
    {"vkCreateSampler", reinterpret_cast<PFN_vkVoidFunction>(layer_CreateSampler)},
    {"vkGetDeviceQueue", reinterpret_cast<PFN_vkVoidFunction>(layer_GetDeviceQueue)},
    {"vkGetDeviceQueue2", reinterpret_cast<PFN_vkVoidFunction>(layer_GetDeviceQueue2)},
    {"vkCreateImageView", reinterpret_cast<PFN_vkVoidFunction>(layer_CreateImageView)},
    {"vkDestroyImageView", reinterpret_cast<PFN_vkVoidFunction>(layer_DestroyImageView)},
    {"vkCmdBindVertexBuffers",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdBindVertexBuffers)},
    {"vkCmdBindVertexBuffers2",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdBindVertexBuffers2)},
    {"vkCmdBindVertexBuffers2EXT",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdBindVertexBuffers2)},
    {"vkCmdBindIndexBuffer", reinterpret_cast<PFN_vkVoidFunction>(layer_CmdBindIndexBuffer)},
    {"vkCmdDrawIndirectCount",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDrawIndirectCount)},
    {"vkCmdDrawIndirectCountKHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDrawIndirectCount)},
    {"vkCmdDrawIndexedIndirectCount",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDrawIndexedIndirectCount)},
    {"vkCmdDrawIndexedIndirectCountKHR",
     reinterpret_cast<PFN_vkVoidFunction>(layer_CmdDrawIndexedIndirectCount)},
    {"vkCreateBuffer", reinterpret_cast<PFN_vkVoidFunction>(layer_CreateBuffer)},
    {"vkDestroyBuffer", reinterpret_cast<PFN_vkVoidFunction>(layer_DestroyBuffer)},
    {"vkBindBufferMemory", reinterpret_cast<PFN_vkVoidFunction>(layer_BindBufferMemory)},
    {"vkMapMemory", reinterpret_cast<PFN_vkVoidFunction>(layer_MapMemory)},
    {"vkUnmapMemory", reinterpret_cast<PFN_vkVoidFunction>(layer_UnmapMemory)},
    {"vkUpdateDescriptorSets",
     reinterpret_cast<PFN_vkVoidFunction>(layer_UpdateDescriptorSets)},
    {"vkAllocateMemory", reinterpret_cast<PFN_vkVoidFunction>(layer_AllocateMemory)},
    {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(layer_FreeMemory)},
};

PFN_vkVoidFunction find_entry(const NameEntry* table, size_t count, const char* name) {
  if (!name) return nullptr;
  for (size_t i = 0; i < count; ++i) {
    if (std::strcmp(table[i].name, name) == 0) return table[i].fn;
  }
  return nullptr;
}

VkLayerInstanceCreateInfo* find_instance_link(const VkInstanceCreateInfo* ci) {
  auto* chain = reinterpret_cast<VkLayerInstanceCreateInfo*>(const_cast<void*>(ci->pNext));
  while (chain) {
    if (chain->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO &&
        chain->function == VK_LAYER_LINK_INFO) {
      return chain;
    }
    chain = reinterpret_cast<VkLayerInstanceCreateInfo*>(const_cast<void*>(chain->pNext));
  }
  return nullptr;
}

VkLayerDeviceCreateInfo* find_device_link(const VkDeviceCreateInfo* ci) {
  auto* chain = reinterpret_cast<VkLayerDeviceCreateInfo*>(const_cast<void*>(ci->pNext));
  while (chain) {
    if (chain->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO &&
        chain->function == VK_LAYER_LINK_INFO) {
      return chain;
    }
    chain = reinterpret_cast<VkLayerDeviceCreateInfo*>(const_cast<void*>(chain->pNext));
  }
  return nullptr;
}

PFN_vkVoidFunction next_instance_fn(VkInstance instance, const char* name) {
  InstanceCtx* ctx = find_instance(instance);
  if (ctx && ctx->down.gipa) return ctx->down.gipa(instance, name);
  if (g_next_gipa) return g_next_gipa(instance, name);
  return nullptr;
}

PFN_vkVoidFunction VKAPI_CALL layer_GetPhysicalDeviceProcAddr(VkInstance instance, const char* name) {
  if (auto fn = find_entry(kPhysicalDeviceEntries,
                           sizeof(kPhysicalDeviceEntries) / sizeof(kPhysicalDeviceEntries[0]),
                           name)) {
    return fn;
  }
  InstanceCtx* ctx = find_instance(instance);
  if (ctx && ctx->GetPhysicalDeviceProcAddr) {
    return ctx->GetPhysicalDeviceProcAddr(instance, name);
  }
  return nullptr;
}

template <typename T>
T resolve_global(const char* name) {
  if (!g_next_gipa) return nullptr;
  return reinterpret_cast<T>(g_next_gipa(nullptr, name));
}

DeviceCtx* device_for(VkDevice device) { return find_device(device); }

}  // namespace

// ---------------------------------------------------------------------------
// M1 instance-level query wrappers
// ---------------------------------------------------------------------------
VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceProperties(
    VkPhysicalDevice physical, VkPhysicalDeviceProperties* props) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceProperties) {
    hook_get_physical_device_properties(ctx, physical, props);
    return;
  }
  auto fn = resolve_global<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties");
  if (fn) fn(physical, props);
}

VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceProperties2(
    VkPhysicalDevice physical, VkPhysicalDeviceProperties2* props) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceProperties2) {
    hook_get_physical_device_properties2(ctx, physical, props);
    return;
  }
  auto fn = resolve_global<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2");
  if (!fn) fn = resolve_global<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2KHR");
  if (fn) fn(physical, props);
}

VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceFeatures2(
    VkPhysicalDevice physical, VkPhysicalDeviceFeatures2* features) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceFeatures2) {
    hook_get_physical_device_features2(ctx, physical, features);
    return;
  }
  auto fn = resolve_global<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2");
  if (!fn) fn = resolve_global<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2KHR");
  if (fn) fn(physical, features);
}

VKAPI_ATTR void VKAPI_CALL layer_GetPhysicalDeviceMemoryProperties2(
    VkPhysicalDevice physical, VkPhysicalDeviceMemoryProperties2* props) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceMemoryProperties2) {
    hook_get_physical_device_memory_properties2(ctx, physical, props);
    return;
  }
  auto fn = resolve_global<PFN_vkGetPhysicalDeviceMemoryProperties2>(
      "vkGetPhysicalDeviceMemoryProperties2");
  if (!fn) fn = resolve_global<PFN_vkGetPhysicalDeviceMemoryProperties2>(
      "vkGetPhysicalDeviceMemoryProperties2KHR");
  if (fn) fn(physical, props);
}

VKAPI_ATTR VkResult VKAPI_CALL layer_EnumerateDeviceExtensionProperties(
    VkPhysicalDevice physical, const char* layer_name, uint32_t* count,
    VkExtensionProperties* properties) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.EnumerateDeviceExtensionProperties) {
    return hook_enumerate_device_extension_properties(ctx, physical, layer_name, count, properties);
  }
  auto fn = resolve_global<PFN_vkEnumerateDeviceExtensionProperties>(
      "vkEnumerateDeviceExtensionProperties");
  return fn ? fn(physical, layer_name, count, properties) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkResult VKAPI_CALL layer_GetPhysicalDeviceSurfaceFormatsKHR(
    VkPhysicalDevice physical, VkSurfaceKHR surface, uint32_t* count,
    VkSurfaceFormatKHR* formats) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceSurfaceFormatsKHR) {
    return hook_get_physical_device_surface_formats(ctx, physical, surface, count, formats);
  }
  auto fn = resolve_global<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(
      "vkGetPhysicalDeviceSurfaceFormatsKHR");
  return fn ? fn(physical, surface, count, formats) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkResult VKAPI_CALL layer_GetPhysicalDeviceSurfaceFormats2KHR(
    VkPhysicalDevice physical, const VkPhysicalDeviceSurfaceInfo2KHR* info, uint32_t* count,
    VkSurfaceFormat2KHR* formats) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceSurfaceFormats2KHR) {
    return hook_get_physical_device_surface_formats2(ctx, physical, info, count, formats);
  }
  auto fn = resolve_global<PFN_vkGetPhysicalDeviceSurfaceFormats2KHR>(
      "vkGetPhysicalDeviceSurfaceFormats2KHR");
  return fn ? fn(physical, info, count, formats) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

// ---------------------------------------------------------------------------
// loader negotiation
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* version) {
  if (!version || version->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) return VK_ERROR_INITIALIZATION_FAILED;

  if (version->loaderLayerInterfaceVersion > CURRENT_LOADER_LAYER_INTERFACE_VERSION) {
    version->loaderLayerInterfaceVersion = CURRENT_LOADER_LAYER_INTERFACE_VERSION;
  }
  version->pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
  version->pfnGetDeviceProcAddr = vkGetDeviceProcAddr;
  version->pfnGetPhysicalDeviceProcAddr = layer_GetPhysicalDeviceProcAddr;

  log_init("layer");
  log_line('I', "PVRMINE layer loaded name=%s version=%s", kLayerName, PVRMINE_VERSION);
  return VK_SUCCESS;
}

// ---------------------------------------------------------------------------
// instance lifetime
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(
    const VkInstanceCreateInfo* create_info, const VkAllocationCallbacks* allocator,
    VkInstance* instance) {
  if (!create_info || !instance) return VK_ERROR_INITIALIZATION_FAILED;

  VkLayerInstanceCreateInfo* link = find_instance_link(create_info);
  if (!link || !link->u.pLayerInfo) {
    if (!g_next_gipa) return VK_ERROR_INITIALIZATION_FAILED;
    auto create = reinterpret_cast<PFN_vkCreateInstance>(g_next_gipa(nullptr, "vkCreateInstance"));
    return create ? create(create_info, allocator, instance) : VK_ERROR_INITIALIZATION_FAILED;
  }

  VkLayerInstanceLink* layer_info = link->u.pLayerInfo;
  const PFN_vkGetInstanceProcAddr next_gipa = layer_info->pfnNextGetInstanceProcAddr;
  const PFN_GetPhysicalDeviceProcAddr next_gpdpa = layer_info->pfnNextGetPhysicalDeviceProcAddr;
  link->u.pLayerInfo = layer_info->pNext;

  auto next_create = reinterpret_cast<PFN_vkCreateInstance>(next_gipa(nullptr, "vkCreateInstance"));
  if (!next_create) return VK_ERROR_INITIALIZATION_FAILED;

  g_next_gipa = next_gipa;
  const VkResult result = next_create(create_info, allocator, instance);
  if (result != VK_SUCCESS) return result;

  auto* ctx = new (std::nothrow) InstanceCtx();
  if (!ctx) return VK_ERROR_OUT_OF_HOST_MEMORY;
  ctx->instance = *instance;
  ctx->proxy = false;
  ctx->down.gipa = next_gipa;
  ctx->down.gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(next_gipa(*instance, "vkGetDeviceProcAddr"));
  ctx->GetPhysicalDeviceProcAddr = next_gpdpa;
  ctx->down_create_device = reinterpret_cast<PFN_vkCreateDevice>(next_gipa(*instance, "vkCreateDevice"));
  build_instance_dispatch(*ctx);
  register_instance(ctx);
  on_instance_created(ctx);
  return VK_SUCCESS;
}

PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyInstance(
    VkInstance instance, const VkAllocationCallbacks* allocator) {
  InstanceCtx* ctx = find_instance(instance);
  if (ctx) {
    auto destroy = ctx->down.DestroyInstance;
    unregister_instance(instance);
    if (destroy) destroy(instance, allocator);
    delete ctx;
    return;
  }
  if (g_next_gipa) {
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(g_next_gipa(instance, "vkDestroyInstance"));
    if (destroy) destroy(instance, allocator);
  }
}

// ---------------------------------------------------------------------------
// device lifetime
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateDevice(
    VkPhysicalDevice physical, const VkDeviceCreateInfo* create_info,
    const VkAllocationCallbacks* allocator, VkDevice* device) {
  if (!create_info || !device) return VK_ERROR_INITIALIZATION_FAILED;

  VkLayerDeviceCreateInfo* link = find_device_link(create_info);
  if (!link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;

  VkLayerDeviceLink* layer_info = link->u.pLayerInfo;
  const PFN_vkGetInstanceProcAddr next_gipa = layer_info->pfnNextGetInstanceProcAddr;
  const PFN_vkGetDeviceProcAddr next_gdpa = layer_info->pfnNextGetDeviceProcAddr;
  link->u.pLayerInfo = layer_info->pNext;

  // The loader does not put the VkInstance into VkDeviceCreateInfo. M0 targets
  // the single-instance Winlator/DXVK process, so recover it from the registry.
  VkInstance instance = VK_NULL_HANDLE;
  InstanceCtx* inst = first_instance();
  if (inst) instance = inst->instance;
  if (!inst) return VK_ERROR_INITIALIZATION_FAILED;

  auto next_create = inst->down.CreateDevice;
  if (!next_create) {
    next_create = reinterpret_cast<PFN_vkCreateDevice>(next_gipa(instance, "vkCreateDevice"));
  }
  if (!next_create) return VK_ERROR_INITIALIZATION_FAILED;

  DeviceCreateInfoFilter filtered;
  const VkDeviceCreateInfo* effective =
      filter_synthetic_device_extensions(create_info, &filtered);
  const VkResult result = next_create(physical, effective, allocator, device);
  if (result != VK_SUCCESS) return result;

  auto* ctx = new (std::nothrow) DeviceCtx();
  if (!ctx) return VK_ERROR_OUT_OF_HOST_MEMORY;
  ctx->device = *device;
  ctx->physical = physical;
  ctx->instance = instance;
  ctx->inst = inst;
  ctx->proxy = false;
  ctx->gdpa = next_gdpa;
  build_device_dispatch(*ctx);
  note_device_queues(ctx, create_info);
  register_device(ctx);
  on_device_created(ctx);
  return VK_SUCCESS;
}

PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyDevice(
    VkDevice device, const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = find_device(device);
  if (ctx) {
    auto destroy = ctx->down.DestroyDevice;
    hook_on_device_destroy(ctx);
    unregister_device(device);
    if (destroy) destroy(device, allocator);
    delete ctx;
    return;
  }
}

// ---------------------------------------------------------------------------
// proc address resolution
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(
    VkInstance instance, const char* name) {
  if (!name) return nullptr;
  if (auto fn = find_entry(kInstanceEntries, sizeof(kInstanceEntries) / sizeof(kInstanceEntries[0]), name)) {
    return fn;
  }
  if (auto fn = find_entry(kDeviceEntries, sizeof(kDeviceEntries) / sizeof(kDeviceEntries[0]), name)) {
    return fn;
  }
  return next_instance_fn(instance, name);
}

PVRMINE_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(
    VkDevice device, const char* name) {
  if (!name) return nullptr;
  if (auto fn = find_entry(kDeviceEntries, sizeof(kDeviceEntries) / sizeof(kDeviceEntries[0]), name)) {
    return fn;
  }
  DeviceCtx* ctx = device_for(device);
  if (ctx && ctx->gdpa) return ctx->gdpa(device, name);
  return nullptr;
}

// ---------------------------------------------------------------------------
// device wrappers
// ---------------------------------------------------------------------------
namespace {
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateImage(VkDevice device, const VkImageCreateInfo* ci,
                                                 const VkAllocationCallbacks* allocator, VkImage* image) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_image(ctx, ci, allocator, image);
}
VKAPI_ATTR void VKAPI_CALL layer_DestroyImage(VkDevice device, VkImage image,
                                              const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_image(ctx, image, allocator);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateShaderModule(VkDevice device,
                                                        const VkShaderModuleCreateInfo* ci,
                                                        const VkAllocationCallbacks* allocator,
                                                        VkShaderModule* module) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_shader_module(ctx, ci, allocator, module);
}
VKAPI_ATTR void VKAPI_CALL layer_DestroyShaderModule(VkDevice device, VkShaderModule module,
                                                     const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_shader_module(ctx, module, allocator);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdPipelineBarrier(
    VkCommandBuffer cmd, VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage,
    VkDependencyFlags dependency_flags, uint32_t memory_count, const VkMemoryBarrier* memory,
    uint32_t buffer_count, const VkBufferMemoryBarrier* buffers, uint32_t image_count,
    const VkImageMemoryBarrier* images) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_pipeline_barrier(ctx, cmd, src_stage, dst_stage, dependency_flags, memory_count,
                              memory, buffer_count, buffers, image_count, images);
  }
}
VKAPI_ATTR void VKAPI_CALL layer_CmdPipelineBarrier2(VkCommandBuffer cmd,
                                                     const VkDependencyInfo* dependency_info) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_pipeline_barrier2(ctx, cmd, dependency_info);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_QueueSubmit(VkQueue queue, uint32_t count,
                                                 const VkSubmitInfo* submits, VkFence fence) {
  DeviceCtx* ctx = first_device();
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_queue_submit(ctx, queue, count, submits, fence);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_QueueSubmit2(VkQueue queue, uint32_t count,
                                                  const VkSubmitInfo2* submits, VkFence fence) {
  DeviceCtx* ctx = first_device();
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_queue_submit2(ctx, queue, count, submits, fence);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_QueuePresentKHR(VkQueue queue,
                                                     const VkPresentInfoKHR* present_info) {
  DeviceCtx* ctx = first_device();
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_queue_present(ctx, queue, present_info);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR* ci,
    const VkAllocationCallbacks* allocator, VkSwapchainKHR* swapchain) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_swapchain(ctx, ci, allocator, swapchain);
}
VKAPI_ATTR void VKAPI_CALL layer_DestroySwapchainKHR(
    VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_swapchain(ctx, swapchain, allocator);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateGraphicsPipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkGraphicsPipelineCreateInfo* infos, const VkAllocationCallbacks* allocator,
    VkPipeline* pipelines) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_graphics_pipelines(ctx, cache, count, infos, allocator, pipelines);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateComputePipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkComputePipelineCreateInfo* infos, const VkAllocationCallbacks* allocator,
    VkPipeline* pipelines) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_compute_pipelines(ctx, cache, count, infos, allocator, pipelines);
}
VKAPI_ATTR void VKAPI_CALL layer_DestroyPipeline(VkDevice device, VkPipeline pipeline,
                                                 const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_pipeline(ctx, pipeline, allocator);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdBindPipeline(VkCommandBuffer cmd,
                                                 VkPipelineBindPoint bind_point,
                                                 VkPipeline pipeline) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_bind_pipeline(ctx, cmd, bind_point, pipeline);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdDraw(VkCommandBuffer cmd, uint32_t vertex_count,
                                         uint32_t instance_count, uint32_t first_vertex,
                                         uint32_t first_instance) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_draw(ctx, cmd, vertex_count, instance_count, first_vertex, first_instance);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndexed(VkCommandBuffer cmd, uint32_t index_count,
                                                uint32_t instance_count, uint32_t first_index,
                                                int32_t vertex_offset, uint32_t first_instance) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_draw_indexed(ctx, cmd, index_count, instance_count, first_index, vertex_offset,
                          first_instance);
  }
}
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndirect(VkCommandBuffer cmd, VkBuffer buffer,
                                                 VkDeviceSize offset, uint32_t draw_count,
                                                 uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_draw_indirect(ctx, cmd, buffer, offset, draw_count, stride);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndexedIndirect(VkCommandBuffer cmd, VkBuffer buffer,
                                                        VkDeviceSize offset, uint32_t draw_count,
                                                        uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_draw_indexed_indirect(ctx, cmd, buffer, offset, draw_count, stride);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdDispatch(VkCommandBuffer cmd, uint32_t group_count_x,
                                             uint32_t group_count_y, uint32_t group_count_z) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_dispatch(ctx, cmd, group_count_x, group_count_y, group_count_z);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdBindDescriptorSets(VkCommandBuffer cmd,
                                                       VkPipelineBindPoint bind_point,
                                                       VkPipelineLayout layout, uint32_t first_set,
                                                       uint32_t descriptor_set_count,
                                                       const VkDescriptorSet* descriptor_sets,
                                                       uint32_t dynamic_offset_count,
                                                       const uint32_t* dynamic_offsets) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_bind_descriptor_sets(ctx, cmd, bind_point, layout, first_set, descriptor_set_count,
                                  descriptor_sets, dynamic_offset_count, dynamic_offsets);
  }
}
VKAPI_ATTR void VKAPI_CALL layer_CmdPushConstants(VkCommandBuffer cmd, VkPipelineLayout layout,
                                                  VkShaderStageFlags stage_flags, uint32_t offset,
                                                  uint32_t size, const void* values) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_push_constants(ctx, cmd, layout, stage_flags, offset, size, values);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateSampler(VkDevice device,
                                                   const VkSamplerCreateInfo* ci,
                                                   const VkAllocationCallbacks* allocator,
                                                   VkSampler* sampler) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_sampler(ctx, ci, allocator, sampler);
}
VKAPI_ATTR void VKAPI_CALL layer_GetDeviceQueue(VkDevice device, uint32_t family_index,
                                                uint32_t queue_index, VkQueue* queue) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_get_device_queue(ctx, family_index, queue_index, queue);
}
VKAPI_ATTR void VKAPI_CALL layer_GetDeviceQueue2(VkDevice device,
                                                 const VkDeviceQueueInfo2* info,
                                                 VkQueue* queue) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_get_device_queue2(ctx, info, queue);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateImageView(VkDevice device,
                                                     const VkImageViewCreateInfo* ci,
                                                     const VkAllocationCallbacks* allocator,
                                                     VkImageView* view) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_image_view(ctx, ci, allocator, view);
}
VKAPI_ATTR void VKAPI_CALL layer_DestroyImageView(VkDevice device, VkImageView view,
                                                  const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_image_view(ctx, view, allocator);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdBindVertexBuffers(VkCommandBuffer cmd, uint32_t first_binding,
                                                      uint32_t binding_count,
                                                      const VkBuffer* buffers,
                                                      const VkDeviceSize* offsets) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_bind_vertex_buffers(ctx, cmd, first_binding, binding_count, buffers, offsets);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdBindVertexBuffers2(
    VkCommandBuffer cmd, uint32_t first_binding, uint32_t binding_count, const VkBuffer* buffers,
    const VkDeviceSize* offsets, const VkDeviceSize* sizes, const VkDeviceSize* strides) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_bind_vertex_buffers2(ctx, cmd, first_binding, binding_count, buffers, offsets, sizes,
                                  strides);
  }
}
VKAPI_ATTR void VKAPI_CALL layer_CmdBindIndexBuffer(VkCommandBuffer cmd, VkBuffer buffer,
                                                    VkDeviceSize offset, VkIndexType index_type) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_bind_index_buffer(ctx, cmd, buffer, offset, index_type);
}
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndirectCount(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_draw_indirect_count(ctx, cmd, buffer, offset, count_buffer, count_buffer_offset,
                                 max_draw_count, stride);
  }
}
VKAPI_ATTR void VKAPI_CALL layer_CmdDrawIndexedIndirectCount(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_draw_indexed_indirect_count(ctx, cmd, buffer, offset, count_buffer,
                                         count_buffer_offset, max_draw_count, stride);
  }
}
VKAPI_ATTR VkResult VKAPI_CALL layer_CreateBuffer(VkDevice device,
                                                  const VkBufferCreateInfo* ci,
                                                  const VkAllocationCallbacks* allocator,
                                                  VkBuffer* buffer) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_buffer(ctx, ci, allocator, buffer);
}
VKAPI_ATTR void VKAPI_CALL layer_DestroyBuffer(VkDevice device, VkBuffer buffer,
                                               const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_buffer(ctx, buffer, allocator);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_BindBufferMemory(VkDevice device, VkBuffer buffer,
                                                      VkDeviceMemory memory,
                                                      VkDeviceSize memory_offset) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_bind_buffer_memory(ctx, buffer, memory, memory_offset);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_MapMemory(VkDevice device, VkDeviceMemory memory,
                                               VkDeviceSize offset, VkDeviceSize size,
                                               VkMemoryMapFlags flags, void** data) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_map_memory(ctx, memory, offset, size, flags, data);
}
VKAPI_ATTR void VKAPI_CALL layer_UnmapMemory(VkDevice device, VkDeviceMemory memory) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_unmap_memory(ctx, memory);
}
VKAPI_ATTR void VKAPI_CALL layer_UpdateDescriptorSets(
    VkDevice device, uint32_t write_count, const VkWriteDescriptorSet* writes,
    uint32_t copy_count, const VkCopyDescriptorSet* copies) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_update_descriptor_sets(ctx, write_count, writes, copy_count, copies);
}
VKAPI_ATTR VkResult VKAPI_CALL layer_AllocateMemory(VkDevice device,
                                                    const VkMemoryAllocateInfo* ci,
                                                    const VkAllocationCallbacks* allocator,
                                                    VkDeviceMemory* memory) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_allocate_memory(ctx, ci, allocator, memory);
}
VKAPI_ATTR void VKAPI_CALL layer_FreeMemory(VkDevice device, VkDeviceMemory memory,
                                            const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_free_memory(ctx, memory, allocator);
}
}  // namespace
