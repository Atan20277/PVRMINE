// PVRMINE proxy libvulkan.so.
//
// Installed as the container's libvulkan.so (with the original renamed to
// libvulkan_real.so) or loaded with LD_PRELOAD. It speaks both protocols:
//   * loader mode: exports vkCreateInstance/vkGetInstanceProcAddr and forwards
//     to the real Vulkan loader (VK_ICD_FILENAMES still selects Vortek).
//   * ICD mode: exports vk_icdGetInstanceProcAddr and forwards to a real ICD.
// Mode selection is automatic (see proxy_real.cpp) and every load writes a
// banner plus a marker file so "is it actually injected?" is never a guess.

#include "vulkan/vulkan.h"

#include "common/log.h"
#include "core/context.h"
#include "core/hooks.h"
#include "proxy/proxy_real.h"

#include <cstring>
#include <new>

using namespace pvrmine;

#define PVRMINE_EXPORT extern "C" __attribute__((visibility("default")))

// ---------------------------------------------------------------------------
// forward declarations
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance*);
PVRMINE_EXPORT void VKAPI_CALL vkDestroyInstance(VkInstance, const VkAllocationCallbacks*);
PVRMINE_EXPORT VkResult VKAPI_CALL vkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice*);
PVRMINE_EXPORT void VKAPI_CALL vkDestroyDevice(VkDevice, const VkAllocationCallbacks*);
PVRMINE_EXPORT VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char*, uint32_t*, VkExtensionProperties*);
PVRMINE_EXPORT VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t*, VkLayerProperties*);
PVRMINE_EXPORT VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t*);
PVRMINE_EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance, const char*);
PVRMINE_EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice, const char*);

VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateImage(VkDevice, const VkImageCreateInfo*, const VkAllocationCallbacks*, VkImage*);
VKAPI_ATTR void VKAPI_CALL proxy_DestroyImage(VkDevice, VkImage, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateShaderModule(VkDevice, const VkShaderModuleCreateInfo*, const VkAllocationCallbacks*, VkShaderModule*);
VKAPI_ATTR void VKAPI_CALL proxy_DestroyShaderModule(VkDevice, VkShaderModule, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL proxy_CmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t, const VkMemoryBarrier*, uint32_t, const VkBufferMemoryBarrier*, uint32_t, const VkImageMemoryBarrier*);
VKAPI_ATTR void VKAPI_CALL proxy_CmdPipelineBarrier2(VkCommandBuffer, const VkDependencyInfo*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_QueueSubmit(VkQueue, uint32_t, const VkSubmitInfo*, VkFence);
VKAPI_ATTR VkResult VKAPI_CALL proxy_QueueSubmit2(VkQueue, uint32_t, const VkSubmitInfo2*, VkFence);
VKAPI_ATTR VkResult VKAPI_CALL proxy_QueuePresentKHR(VkQueue, const VkPresentInfoKHR*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR*, const VkAllocationCallbacks*, VkSwapchainKHR*);
VKAPI_ATTR void VKAPI_CALL proxy_DestroySwapchainKHR(VkDevice, VkSwapchainKHR, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateGraphicsPipelines(VkDevice, VkPipelineCache, uint32_t, const VkGraphicsPipelineCreateInfo*, const VkAllocationCallbacks*, VkPipeline*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateComputePipelines(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo*, const VkAllocationCallbacks*, VkPipeline*);
VKAPI_ATTR void VKAPI_CALL proxy_DestroyPipeline(VkDevice, VkPipeline, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindPipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline);
VKAPI_ATTR void VKAPI_CALL proxy_CmdDraw(VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndexed(VkCommandBuffer, uint32_t, uint32_t, uint32_t, int32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndirect(VkCommandBuffer, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndexedIndirect(VkCommandBuffer, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL proxy_CmdDispatch(VkCommandBuffer, uint32_t, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindDescriptorSets(VkCommandBuffer, VkPipelineBindPoint, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet*, uint32_t, const uint32_t*);
VKAPI_ATTR void VKAPI_CALL proxy_CmdPushConstants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, uint32_t, uint32_t, const void*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateSampler(VkDevice, const VkSamplerCreateInfo*, const VkAllocationCallbacks*, VkSampler*);
VKAPI_ATTR void VKAPI_CALL proxy_GetDeviceQueue(VkDevice, uint32_t, uint32_t, VkQueue*);
VKAPI_ATTR void VKAPI_CALL proxy_GetDeviceQueue2(VkDevice, const VkDeviceQueueInfo2*, VkQueue*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateImageView(VkDevice, const VkImageViewCreateInfo*, const VkAllocationCallbacks*, VkImageView*);
VKAPI_ATTR void VKAPI_CALL proxy_DestroyImageView(VkDevice, VkImageView, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindVertexBuffers(VkCommandBuffer, uint32_t, uint32_t, const VkBuffer*, const VkDeviceSize*);
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindVertexBuffers2(VkCommandBuffer, uint32_t, uint32_t, const VkBuffer*, const VkDeviceSize*, const VkDeviceSize*, const VkDeviceSize*);
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindIndexBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkIndexType);
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndirectCount(VkCommandBuffer, VkBuffer, VkDeviceSize, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndexedIndirectCount(VkCommandBuffer, VkBuffer, VkDeviceSize, VkBuffer, VkDeviceSize, uint32_t, uint32_t);
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateBuffer(VkDevice, const VkBufferCreateInfo*, const VkAllocationCallbacks*, VkBuffer*);
VKAPI_ATTR void VKAPI_CALL proxy_DestroyBuffer(VkDevice, VkBuffer, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_BindBufferMemory(VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize);
VKAPI_ATTR VkResult VKAPI_CALL proxy_MapMemory(VkDevice, VkDeviceMemory, VkDeviceSize, VkDeviceSize, VkMemoryMapFlags, void**);
VKAPI_ATTR void VKAPI_CALL proxy_UnmapMemory(VkDevice, VkDeviceMemory);
VKAPI_ATTR void VKAPI_CALL proxy_UpdateDescriptorSets(VkDevice, uint32_t, const VkWriteDescriptorSet*, uint32_t, const VkCopyDescriptorSet*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_AllocateMemory(VkDevice, const VkMemoryAllocateInfo*, const VkAllocationCallbacks*, VkDeviceMemory*);
VKAPI_ATTR void VKAPI_CALL proxy_FreeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceProperties(VkPhysicalDevice, VkPhysicalDeviceProperties*);
VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceProperties2(VkPhysicalDevice, VkPhysicalDeviceProperties2*);
VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2*);
VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_EnumerateDeviceExtensionProperties(VkPhysicalDevice, const char*, uint32_t*, VkExtensionProperties*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t*, VkSurfaceFormatKHR*);
VKAPI_ATTR VkResult VKAPI_CALL proxy_GetPhysicalDeviceSurfaceFormats2KHR(VkPhysicalDevice, const VkPhysicalDeviceSurfaceInfo2KHR*, uint32_t*, VkSurfaceFormat2KHR*);

namespace {

struct Entry {
  const char* name;
  PFN_vkVoidFunction fn;
};

const Entry kInstanceEntries[] = {
    {"vkCreateInstance", reinterpret_cast<PFN_vkVoidFunction>(vkCreateInstance)},
    {"vkDestroyInstance", reinterpret_cast<PFN_vkVoidFunction>(vkDestroyInstance)},
    {"vkCreateDevice", reinterpret_cast<PFN_vkVoidFunction>(vkCreateDevice)},
    {"vkDestroyDevice", reinterpret_cast<PFN_vkVoidFunction>(vkDestroyDevice)},
    {"vkEnumerateInstanceExtensionProperties",
     reinterpret_cast<PFN_vkVoidFunction>(vkEnumerateInstanceExtensionProperties)},
    {"vkEnumerateInstanceLayerProperties",
     reinterpret_cast<PFN_vkVoidFunction>(vkEnumerateInstanceLayerProperties)},
    {"vkEnumerateInstanceVersion", reinterpret_cast<PFN_vkVoidFunction>(vkEnumerateInstanceVersion)},
    {"vkGetInstanceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(vkGetInstanceProcAddr)},
    {"vkGetDeviceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(vkGetDeviceProcAddr)},
    {"vkGetPhysicalDeviceProperties",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceProperties)},
    {"vkGetPhysicalDeviceProperties2",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceProperties2)},
    {"vkGetPhysicalDeviceProperties2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceProperties2)},
    {"vkGetPhysicalDeviceFeatures2",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceFeatures2)},
    {"vkGetPhysicalDeviceFeatures2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceFeatures2)},
    {"vkGetPhysicalDeviceMemoryProperties2",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceMemoryProperties2)},
    {"vkGetPhysicalDeviceMemoryProperties2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceMemoryProperties2)},
    {"vkEnumerateDeviceExtensionProperties",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_EnumerateDeviceExtensionProperties)},
    {"vkGetPhysicalDeviceSurfaceFormatsKHR",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceSurfaceFormatsKHR)},
    {"vkGetPhysicalDeviceSurfaceFormats2KHR",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_GetPhysicalDeviceSurfaceFormats2KHR)},
};

const Entry kDeviceEntries[] = {
    {"vkDestroyDevice", reinterpret_cast<PFN_vkVoidFunction>(vkDestroyDevice)},
    {"vkCreateImage", reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateImage)},
    {"vkDestroyImage", reinterpret_cast<PFN_vkVoidFunction>(proxy_DestroyImage)},
    {"vkCreateShaderModule", reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateShaderModule)},
    {"vkDestroyShaderModule", reinterpret_cast<PFN_vkVoidFunction>(proxy_DestroyShaderModule)},
    {"vkCmdPipelineBarrier", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdPipelineBarrier)},
    {"vkCmdPipelineBarrier2", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdPipelineBarrier2)},
    {"vkCmdPipelineBarrier2KHR", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdPipelineBarrier2)},
    {"vkQueueSubmit", reinterpret_cast<PFN_vkVoidFunction>(proxy_QueueSubmit)},
    {"vkQueueSubmit2", reinterpret_cast<PFN_vkVoidFunction>(proxy_QueueSubmit2)},
    {"vkQueueSubmit2KHR", reinterpret_cast<PFN_vkVoidFunction>(proxy_QueueSubmit2)},
    {"vkQueuePresentKHR", reinterpret_cast<PFN_vkVoidFunction>(proxy_QueuePresentKHR)},
    {"vkCreateSwapchainKHR", reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateSwapchainKHR)},
    {"vkDestroySwapchainKHR", reinterpret_cast<PFN_vkVoidFunction>(proxy_DestroySwapchainKHR)},
    {"vkCreateGraphicsPipelines",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateGraphicsPipelines)},
    {"vkCreateComputePipelines",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateComputePipelines)},
    {"vkDestroyPipeline", reinterpret_cast<PFN_vkVoidFunction>(proxy_DestroyPipeline)},
    {"vkCmdBindPipeline", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdBindPipeline)},
    {"vkCmdDraw", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDraw)},
    {"vkCmdDrawIndexed", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDrawIndexed)},
    {"vkCmdDrawIndirect", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDrawIndirect)},
    {"vkCmdDrawIndexedIndirect",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDrawIndexedIndirect)},
    {"vkCmdDispatch", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDispatch)},
    {"vkCmdBindDescriptorSets",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdBindDescriptorSets)},
    {"vkCmdPushConstants", reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdPushConstants)},
    {"vkCreateSampler", reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateSampler)},
    {"vkGetDeviceQueue", reinterpret_cast<PFN_vkVoidFunction>(proxy_GetDeviceQueue)},
    {"vkGetDeviceQueue2", reinterpret_cast<PFN_vkVoidFunction>(proxy_GetDeviceQueue2)},
    {"vkCreateImageView", reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateImageView)},
    {"vkDestroyImageView", reinterpret_cast<PFN_vkVoidFunction>(proxy_DestroyImageView)},
    {"vkCmdBindVertexBuffers",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdBindVertexBuffers)},
    {"vkCmdBindVertexBuffers2",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdBindVertexBuffers2)},
    {"vkCmdBindVertexBuffers2EXT",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdBindVertexBuffers2)},
    {"vkCmdBindIndexBuffer",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdBindIndexBuffer)},
    {"vkCmdDrawIndirectCount",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDrawIndirectCount)},
    {"vkCmdDrawIndirectCountKHR",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDrawIndirectCount)},
    {"vkCmdDrawIndexedIndirectCount",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDrawIndexedIndirectCount)},
    {"vkCmdDrawIndexedIndirectCountKHR",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_CmdDrawIndexedIndirectCount)},
    {"vkCreateBuffer", reinterpret_cast<PFN_vkVoidFunction>(proxy_CreateBuffer)},
    {"vkDestroyBuffer", reinterpret_cast<PFN_vkVoidFunction>(proxy_DestroyBuffer)},
    {"vkBindBufferMemory", reinterpret_cast<PFN_vkVoidFunction>(proxy_BindBufferMemory)},
    {"vkMapMemory", reinterpret_cast<PFN_vkVoidFunction>(proxy_MapMemory)},
    {"vkUnmapMemory", reinterpret_cast<PFN_vkVoidFunction>(proxy_UnmapMemory)},
    {"vkUpdateDescriptorSets",
     reinterpret_cast<PFN_vkVoidFunction>(proxy_UpdateDescriptorSets)},
    {"vkAllocateMemory", reinterpret_cast<PFN_vkVoidFunction>(proxy_AllocateMemory)},
    {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(proxy_FreeMemory)},
};

PFN_vkVoidFunction find_entry(const Entry* table, size_t count, const char* name) {
  if (!name) return nullptr;
  for (size_t i = 0; i < count; ++i) {
    if (std::strcmp(table[i].name, name) == 0) return table[i].fn;
  }
  return nullptr;
}

DeviceCtx* device_for(VkDevice device) {
  DeviceCtx* ctx = find_device(device);
  return ctx ? ctx : first_device();
}

PFN_vkVoidFunction real_instance_fn(VkInstance instance, const char* name) {
  PFN_vkGetInstanceProcAddr gipa = real_gipa();
  if (!gipa) return nullptr;
  return gipa(instance, name);
}

template <typename T>
T real_global(const char* name) {
  if (auto fn = reinterpret_cast<T>(real_symbol(name))) return fn;
  return reinterpret_cast<T>(real_instance_fn(nullptr, name));
}

}  // namespace

// Load the real implementation lazily on the first Vulkan call. Deliberately
// not an ELF constructor: constructors can run before this library's C++
// static initializers, and the proxy must never observe half-initialized state.

// ---------------------------------------------------------------------------
// instance lifetime
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(
    const char* layer_name, uint32_t* count, VkExtensionProperties* properties) {
  auto fn = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
      real_symbol("vkEnumerateInstanceExtensionProperties"));
  if (!fn) {
    auto gipa = real_gipa();
    if (gipa) {
      fn = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
          gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
    }
  }
  if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
  return fn(layer_name, count, properties);
}

PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(
    uint32_t* count, VkLayerProperties* properties) {
  auto fn = reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(
      real_symbol("vkEnumerateInstanceLayerProperties"));
  if (!fn) {
    auto gipa = real_gipa();
    if (gipa) {
      fn = reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(
          gipa(nullptr, "vkEnumerateInstanceLayerProperties"));
    }
  }
  if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
  return fn(count, properties);
}

PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t* api_version) {
  auto fn = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(real_symbol("vkEnumerateInstanceVersion"));
  if (!fn) {
    auto gipa = real_gipa();
    if (gipa) {
      fn = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(gipa(nullptr, "vkEnumerateInstanceVersion"));
    }
  }
  if (fn) return fn(api_version);
  if (api_version) *api_version = VK_API_VERSION_1_0;
  return VK_SUCCESS;
}

PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(
    const VkInstanceCreateInfo* create_info, const VkAllocationCallbacks* allocator,
    VkInstance* instance) {
  if (!create_info || !instance) return VK_ERROR_INITIALIZATION_FAILED;
  ensure_real_loaded();

  auto next_create = reinterpret_cast<PFN_vkCreateInstance>(real_symbol("vkCreateInstance"));
  if (!next_create) {
    auto gipa = real_gipa();
    if (gipa) next_create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
  }
  if (!next_create) {
    log_line('E', "proxy: real vkCreateInstance is unavailable");
    return VK_ERROR_INITIALIZATION_FAILED;
  }

  const VkResult result = next_create(create_info, allocator, instance);
  if (result != VK_SUCCESS) return result;

  auto* ctx = new (std::nothrow) InstanceCtx();
  if (!ctx) return VK_ERROR_OUT_OF_HOST_MEMORY;
  ctx->instance = *instance;
  ctx->proxy = true;
  ctx->icd = real_is_icd();
  ctx->down.gipa = real_gipa();
  ctx->down.gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
      ctx->down.gipa(*instance, "vkGetDeviceProcAddr"));
  ctx->down_create_device =
      reinterpret_cast<PFN_vkCreateDevice>(ctx->down.gipa(*instance, "vkCreateDevice"));
  build_instance_dispatch(*ctx);
  register_instance(ctx);
  on_instance_created(ctx);
  return VK_SUCCESS;
}

PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyInstance(
    VkInstance instance, const VkAllocationCallbacks* allocator) {
  if (!instance) return;
  InstanceCtx* ctx = find_instance(instance);
  if (!ctx) return;
  auto destroy = ctx->down.DestroyInstance;
  unregister_instance(instance);
  if (destroy) destroy(instance, allocator);
  delete ctx;
}

// ---------------------------------------------------------------------------
// device lifetime
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateDevice(
    VkPhysicalDevice physical, const VkDeviceCreateInfo* create_info,
    const VkAllocationCallbacks* allocator, VkDevice* device) {
  if (!create_info || !device) return VK_ERROR_INITIALIZATION_FAILED;

  InstanceCtx* inst = first_instance();
  if (!inst) {
    log_line('E', "proxy: vkCreateDevice without a registered instance");
    return VK_ERROR_INITIALIZATION_FAILED;
  }
  auto next_create = inst->down.CreateDevice;
  if (!next_create) {
    next_create = reinterpret_cast<PFN_vkCreateDevice>(
        inst->down.gipa(inst->instance, "vkCreateDevice"));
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
  ctx->instance = inst->instance;
  ctx->inst = inst;
  ctx->proxy = true;
  ctx->icd = inst->icd;
  ctx->gdpa = inst->down.gdpa;
  build_device_dispatch(*ctx);
  note_device_queues(ctx, create_info);
  register_device(ctx);
  on_device_created(ctx);
  return VK_SUCCESS;
}

PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyDevice(
    VkDevice device, const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = find_device(device);
  if (!ctx) return;
  auto destroy = ctx->down.DestroyDevice;
  hook_on_device_destroy(ctx);
  unregister_device(device);
  if (destroy) destroy(device, allocator);
  delete ctx;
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
  InstanceCtx* ctx = find_instance(instance);
  if (ctx && ctx->down.gipa) return ctx->down.gipa(instance, name);
  return real_instance_fn(instance, name);
}

PVRMINE_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(
    VkDevice device, const char* name) {
  if (!name) return nullptr;
  if (auto fn = find_entry(kDeviceEntries, sizeof(kDeviceEntries) / sizeof(kDeviceEntries[0]), name)) {
    return fn;
  }
  DeviceCtx* ctx = find_device(device);
  if (ctx && ctx->gdpa) return ctx->gdpa(device, name);
  return nullptr;
}

// ---------------------------------------------------------------------------
// M1 instance-level query wrappers
// ---------------------------------------------------------------------------
VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceProperties(
    VkPhysicalDevice physical, VkPhysicalDeviceProperties* props) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceProperties) {
    hook_get_physical_device_properties(ctx, physical, props);
    return;
  }
  auto fn = real_global<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties");
  if (fn) fn(physical, props);
}

VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceProperties2(
    VkPhysicalDevice physical, VkPhysicalDeviceProperties2* props) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceProperties2) {
    hook_get_physical_device_properties2(ctx, physical, props);
    return;
  }
  auto fn = real_global<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2");
  if (!fn) fn = real_global<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2KHR");
  if (fn) fn(physical, props);
}

VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceFeatures2(
    VkPhysicalDevice physical, VkPhysicalDeviceFeatures2* features) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceFeatures2) {
    hook_get_physical_device_features2(ctx, physical, features);
    return;
  }
  auto fn = real_global<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2");
  if (!fn) fn = real_global<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2KHR");
  if (fn) fn(physical, features);
}

VKAPI_ATTR void VKAPI_CALL proxy_GetPhysicalDeviceMemoryProperties2(
    VkPhysicalDevice physical, VkPhysicalDeviceMemoryProperties2* props) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceMemoryProperties2) {
    hook_get_physical_device_memory_properties2(ctx, physical, props);
    return;
  }
  auto fn = real_global<PFN_vkGetPhysicalDeviceMemoryProperties2>(
      "vkGetPhysicalDeviceMemoryProperties2");
  if (!fn) fn = real_global<PFN_vkGetPhysicalDeviceMemoryProperties2>(
      "vkGetPhysicalDeviceMemoryProperties2KHR");
  if (fn) fn(physical, props);
}

VKAPI_ATTR VkResult VKAPI_CALL proxy_EnumerateDeviceExtensionProperties(
    VkPhysicalDevice physical, const char* layer_name, uint32_t* count,
    VkExtensionProperties* properties) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.EnumerateDeviceExtensionProperties) {
    return hook_enumerate_device_extension_properties(ctx, physical, layer_name, count, properties);
  }
  auto fn = real_global<PFN_vkEnumerateDeviceExtensionProperties>(
      "vkEnumerateDeviceExtensionProperties");
  return fn ? fn(physical, layer_name, count, properties) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkResult VKAPI_CALL proxy_GetPhysicalDeviceSurfaceFormatsKHR(
    VkPhysicalDevice physical, VkSurfaceKHR surface, uint32_t* count,
    VkSurfaceFormatKHR* formats) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceSurfaceFormatsKHR) {
    return hook_get_physical_device_surface_formats(ctx, physical, surface, count, formats);
  }
  auto fn =
      real_global<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>("vkGetPhysicalDeviceSurfaceFormatsKHR");
  return fn ? fn(physical, surface, count, formats) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkResult VKAPI_CALL proxy_GetPhysicalDeviceSurfaceFormats2KHR(
    VkPhysicalDevice physical, const VkPhysicalDeviceSurfaceInfo2KHR* info, uint32_t* count,
    VkSurfaceFormat2KHR* formats) {
  InstanceCtx* ctx = first_instance();
  if (ctx && ctx->down.GetPhysicalDeviceSurfaceFormats2KHR) {
    return hook_get_physical_device_surface_formats2(ctx, physical, info, count, formats);
  }
  auto fn = real_global<PFN_vkGetPhysicalDeviceSurfaceFormats2KHR>(
      "vkGetPhysicalDeviceSurfaceFormats2KHR");
  return fn ? fn(physical, info, count, formats) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

// ---------------------------------------------------------------------------
// device wrappers
// ---------------------------------------------------------------------------
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateImage(VkDevice device, const VkImageCreateInfo* ci,
                                                 const VkAllocationCallbacks* allocator, VkImage* image) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_image(ctx, ci, allocator, image);
}
VKAPI_ATTR void VKAPI_CALL proxy_DestroyImage(VkDevice device, VkImage image,
                                              const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_image(ctx, image, allocator);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateShaderModule(VkDevice device,
                                                        const VkShaderModuleCreateInfo* ci,
                                                        const VkAllocationCallbacks* allocator,
                                                        VkShaderModule* module) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_shader_module(ctx, ci, allocator, module);
}
VKAPI_ATTR void VKAPI_CALL proxy_DestroyShaderModule(VkDevice device, VkShaderModule module,
                                                     const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_shader_module(ctx, module, allocator);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdPipelineBarrier(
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
VKAPI_ATTR void VKAPI_CALL proxy_CmdPipelineBarrier2(VkCommandBuffer cmd,
                                                     const VkDependencyInfo* dependency_info) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_pipeline_barrier2(ctx, cmd, dependency_info);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_QueueSubmit(VkQueue queue, uint32_t count,
                                                 const VkSubmitInfo* submits, VkFence fence) {
  DeviceCtx* ctx = first_device();
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_queue_submit(ctx, queue, count, submits, fence);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_QueueSubmit2(VkQueue queue, uint32_t count,
                                                  const VkSubmitInfo2* submits, VkFence fence) {
  DeviceCtx* ctx = first_device();
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_queue_submit2(ctx, queue, count, submits, fence);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_QueuePresentKHR(VkQueue queue,
                                                     const VkPresentInfoKHR* present_info) {
  DeviceCtx* ctx = first_device();
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_queue_present(ctx, queue, present_info);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR* ci,
    const VkAllocationCallbacks* allocator, VkSwapchainKHR* swapchain) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_swapchain(ctx, ci, allocator, swapchain);
}
VKAPI_ATTR void VKAPI_CALL proxy_DestroySwapchainKHR(
    VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_swapchain(ctx, swapchain, allocator);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateGraphicsPipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkGraphicsPipelineCreateInfo* infos, const VkAllocationCallbacks* allocator,
    VkPipeline* pipelines) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_graphics_pipelines(ctx, cache, count, infos, allocator, pipelines);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateComputePipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkComputePipelineCreateInfo* infos, const VkAllocationCallbacks* allocator,
    VkPipeline* pipelines) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_compute_pipelines(ctx, cache, count, infos, allocator, pipelines);
}
VKAPI_ATTR void VKAPI_CALL proxy_DestroyPipeline(VkDevice device, VkPipeline pipeline,
                                                 const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_pipeline(ctx, pipeline, allocator);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindPipeline(VkCommandBuffer cmd,
                                                 VkPipelineBindPoint bind_point,
                                                 VkPipeline pipeline) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_bind_pipeline(ctx, cmd, bind_point, pipeline);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdDraw(VkCommandBuffer cmd, uint32_t vertex_count,
                                         uint32_t instance_count, uint32_t first_vertex,
                                         uint32_t first_instance) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_draw(ctx, cmd, vertex_count, instance_count, first_vertex, first_instance);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndexed(VkCommandBuffer cmd, uint32_t index_count,
                                                uint32_t instance_count, uint32_t first_index,
                                                int32_t vertex_offset, uint32_t first_instance) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_draw_indexed(ctx, cmd, index_count, instance_count, first_index, vertex_offset,
                          first_instance);
  }
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndirect(VkCommandBuffer cmd, VkBuffer buffer,
                                                 VkDeviceSize offset, uint32_t draw_count,
                                                 uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_draw_indirect(ctx, cmd, buffer, offset, draw_count, stride);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndexedIndirect(VkCommandBuffer cmd, VkBuffer buffer,
                                                        VkDeviceSize offset, uint32_t draw_count,
                                                        uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_draw_indexed_indirect(ctx, cmd, buffer, offset, draw_count, stride);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdDispatch(VkCommandBuffer cmd, uint32_t group_count_x,
                                             uint32_t group_count_y, uint32_t group_count_z) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_dispatch(ctx, cmd, group_count_x, group_count_y, group_count_z);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindDescriptorSets(VkCommandBuffer cmd,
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
VKAPI_ATTR void VKAPI_CALL proxy_CmdPushConstants(VkCommandBuffer cmd, VkPipelineLayout layout,
                                                  VkShaderStageFlags stage_flags, uint32_t offset,
                                                  uint32_t size, const void* values) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_push_constants(ctx, cmd, layout, stage_flags, offset, size, values);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateSampler(VkDevice device,
                                                   const VkSamplerCreateInfo* ci,
                                                   const VkAllocationCallbacks* allocator,
                                                   VkSampler* sampler) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_sampler(ctx, ci, allocator, sampler);
}
VKAPI_ATTR void VKAPI_CALL proxy_GetDeviceQueue(VkDevice device, uint32_t family_index,
                                                uint32_t queue_index, VkQueue* queue) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_get_device_queue(ctx, family_index, queue_index, queue);
}
VKAPI_ATTR void VKAPI_CALL proxy_GetDeviceQueue2(VkDevice device,
                                                 const VkDeviceQueueInfo2* info,
                                                 VkQueue* queue) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_get_device_queue2(ctx, info, queue);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateImageView(VkDevice device,
                                                     const VkImageViewCreateInfo* ci,
                                                     const VkAllocationCallbacks* allocator,
                                                     VkImageView* view) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_image_view(ctx, ci, allocator, view);
}
VKAPI_ATTR void VKAPI_CALL proxy_DestroyImageView(VkDevice device, VkImageView view,
                                                  const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_image_view(ctx, view, allocator);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindVertexBuffers(VkCommandBuffer cmd, uint32_t first_binding,
                                                      uint32_t binding_count,
                                                      const VkBuffer* buffers,
                                                      const VkDeviceSize* offsets) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_bind_vertex_buffers(ctx, cmd, first_binding, binding_count, buffers, offsets);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindVertexBuffers2(
    VkCommandBuffer cmd, uint32_t first_binding, uint32_t binding_count, const VkBuffer* buffers,
    const VkDeviceSize* offsets, const VkDeviceSize* sizes, const VkDeviceSize* strides) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_bind_vertex_buffers2(ctx, cmd, first_binding, binding_count, buffers, offsets, sizes,
                                  strides);
  }
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdBindIndexBuffer(VkCommandBuffer cmd, VkBuffer buffer,
                                                    VkDeviceSize offset, VkIndexType index_type) {
  DeviceCtx* ctx = first_device();
  if (ctx) hook_cmd_bind_index_buffer(ctx, cmd, buffer, offset, index_type);
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndirectCount(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_draw_indirect_count(ctx, cmd, buffer, offset, count_buffer, count_buffer_offset,
                                 max_draw_count, stride);
  }
}
VKAPI_ATTR void VKAPI_CALL proxy_CmdDrawIndexedIndirectCount(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  DeviceCtx* ctx = first_device();
  if (ctx) {
    hook_cmd_draw_indexed_indirect_count(ctx, cmd, buffer, offset, count_buffer,
                                         count_buffer_offset, max_draw_count, stride);
  }
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_CreateBuffer(VkDevice device,
                                                  const VkBufferCreateInfo* ci,
                                                  const VkAllocationCallbacks* allocator,
                                                  VkBuffer* buffer) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_create_buffer(ctx, ci, allocator, buffer);
}
VKAPI_ATTR void VKAPI_CALL proxy_DestroyBuffer(VkDevice device, VkBuffer buffer,
                                               const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_destroy_buffer(ctx, buffer, allocator);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_BindBufferMemory(VkDevice device, VkBuffer buffer,
                                                      VkDeviceMemory memory,
                                                      VkDeviceSize memory_offset) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_bind_buffer_memory(ctx, buffer, memory, memory_offset);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_MapMemory(VkDevice device, VkDeviceMemory memory,
                                               VkDeviceSize offset, VkDeviceSize size,
                                               VkMemoryMapFlags flags, void** data) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_map_memory(ctx, memory, offset, size, flags, data);
}
VKAPI_ATTR void VKAPI_CALL proxy_UnmapMemory(VkDevice device, VkDeviceMemory memory) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_unmap_memory(ctx, memory);
}
VKAPI_ATTR void VKAPI_CALL proxy_UpdateDescriptorSets(
    VkDevice device, uint32_t write_count, const VkWriteDescriptorSet* writes,
    uint32_t copy_count, const VkCopyDescriptorSet* copies) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_update_descriptor_sets(ctx, write_count, writes, copy_count, copies);
}
VKAPI_ATTR VkResult VKAPI_CALL proxy_AllocateMemory(VkDevice device,
                                                    const VkMemoryAllocateInfo* ci,
                                                    const VkAllocationCallbacks* allocator,
                                                    VkDeviceMemory* memory) {
  DeviceCtx* ctx = device_for(device);
  if (!ctx) return VK_ERROR_INITIALIZATION_FAILED;
  return hook_allocate_memory(ctx, ci, allocator, memory);
}
VKAPI_ATTR void VKAPI_CALL proxy_FreeMemory(VkDevice device, VkDeviceMemory memory,
                                            const VkAllocationCallbacks* allocator) {
  DeviceCtx* ctx = device_for(device);
  if (ctx) hook_free_memory(ctx, memory, allocator);
}

// ---------------------------------------------------------------------------
// direct exports
//
// Wine/Box64 usually goes through vkGetDeviceProcAddr, but some builds resolve
// these names with dlsym() on libvulkan.so. Exporting them makes the proxy
// intercept both paths.
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateImage(
    VkDevice device, const VkImageCreateInfo* ci, const VkAllocationCallbacks* allocator,
    VkImage* image) {
  return proxy_CreateImage(device, ci, allocator, image);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyImage(
    VkDevice device, VkImage image, const VkAllocationCallbacks* allocator) {
  proxy_DestroyImage(device, image, allocator);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateShaderModule(
    VkDevice device, const VkShaderModuleCreateInfo* ci, const VkAllocationCallbacks* allocator,
    VkShaderModule* module) {
  return proxy_CreateShaderModule(device, ci, allocator, module);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyShaderModule(
    VkDevice device, VkShaderModule module, const VkAllocationCallbacks* allocator) {
  proxy_DestroyShaderModule(device, module, allocator);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier(
    VkCommandBuffer cmd, VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage,
    VkDependencyFlags dependency_flags, uint32_t memory_count, const VkMemoryBarrier* memory,
    uint32_t buffer_count, const VkBufferMemoryBarrier* buffers, uint32_t image_count,
    const VkImageMemoryBarrier* images) {
  proxy_CmdPipelineBarrier(cmd, src_stage, dst_stage, dependency_flags, memory_count, memory,
                           buffer_count, buffers, image_count, images);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier2(VkCommandBuffer cmd,
                                                                const VkDependencyInfo* info) {
  proxy_CmdPipelineBarrier2(cmd, info);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier2KHR(VkCommandBuffer cmd,
                                                                   const VkDependencyInfo* info) {
  proxy_CmdPipelineBarrier2(cmd, info);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateGraphicsPipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkGraphicsPipelineCreateInfo* infos, const VkAllocationCallbacks* allocator,
    VkPipeline* pipelines) {
  return proxy_CreateGraphicsPipelines(device, cache, count, infos, allocator, pipelines);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateComputePipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkComputePipelineCreateInfo* infos, const VkAllocationCallbacks* allocator,
    VkPipeline* pipelines) {
  return proxy_CreateComputePipelines(device, cache, count, infos, allocator, pipelines);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyPipeline(VkDevice device, VkPipeline pipeline,
                                                           const VkAllocationCallbacks* allocator) {
  proxy_DestroyPipeline(device, pipeline, allocator);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdBindPipeline(VkCommandBuffer cmd,
                                                           VkPipelineBindPoint bind_point,
                                                           VkPipeline pipeline) {
  proxy_CmdBindPipeline(cmd, bind_point, pipeline);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDraw(VkCommandBuffer cmd, uint32_t vertex_count,
                                                    uint32_t instance_count, uint32_t first_vertex,
                                                    uint32_t first_instance) {
  proxy_CmdDraw(cmd, vertex_count, instance_count, first_vertex, first_instance);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexed(VkCommandBuffer cmd,
                                                           uint32_t index_count,
                                                           uint32_t instance_count,
                                                           uint32_t first_index,
                                                           int32_t vertex_offset,
                                                           uint32_t first_instance) {
  proxy_CmdDrawIndexed(cmd, index_count, instance_count, first_index, vertex_offset,
                       first_instance);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndirect(VkCommandBuffer cmd, VkBuffer buffer,
                                                           VkDeviceSize offset, uint32_t draw_count,
                                                           uint32_t stride) {
  proxy_CmdDrawIndirect(cmd, buffer, offset, draw_count, stride);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexedIndirect(VkCommandBuffer cmd,
                                                                  VkBuffer buffer,
                                                                  VkDeviceSize offset,
                                                                  uint32_t draw_count,
                                                                  uint32_t stride) {
  proxy_CmdDrawIndexedIndirect(cmd, buffer, offset, draw_count, stride);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDispatch(VkCommandBuffer cmd, uint32_t group_count_x,
                                                        uint32_t group_count_y,
                                                        uint32_t group_count_z) {
  proxy_CmdDispatch(cmd, group_count_x, group_count_y, group_count_z);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdBindDescriptorSets(
    VkCommandBuffer cmd, VkPipelineBindPoint bind_point, VkPipelineLayout layout,
    uint32_t first_set, uint32_t descriptor_set_count, const VkDescriptorSet* descriptor_sets,
    uint32_t dynamic_offset_count, const uint32_t* dynamic_offsets) {
  proxy_CmdBindDescriptorSets(cmd, bind_point, layout, first_set, descriptor_set_count,
                              descriptor_sets, dynamic_offset_count, dynamic_offsets);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdPushConstants(VkCommandBuffer cmd,
                                                            VkPipelineLayout layout,
                                                            VkShaderStageFlags stage_flags,
                                                            uint32_t offset, uint32_t size,
                                                            const void* values) {
  proxy_CmdPushConstants(cmd, layout, stage_flags, offset, size, values);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateSampler(VkDevice device,
                                                             const VkSamplerCreateInfo* ci,
                                                             const VkAllocationCallbacks* allocator,
                                                             VkSampler* sampler) {
  return proxy_CreateSampler(device, ci, allocator, sampler);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetDeviceQueue(VkDevice device, uint32_t family_index,
                                                           uint32_t queue_index, VkQueue* queue) {
  proxy_GetDeviceQueue(device, family_index, queue_index, queue);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetDeviceQueue2(VkDevice device,
                                                            const VkDeviceQueueInfo2* info,
                                                            VkQueue* queue) {
  proxy_GetDeviceQueue2(device, info, queue);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateImageView(
    VkDevice device, const VkImageViewCreateInfo* ci, const VkAllocationCallbacks* allocator,
    VkImageView* view) {
  return proxy_CreateImageView(device, ci, allocator, view);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyImageView(
    VkDevice device, VkImageView view, const VkAllocationCallbacks* allocator) {
  proxy_DestroyImageView(device, view, allocator);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers(VkCommandBuffer cmd,
                                                                 uint32_t first_binding,
                                                                 uint32_t binding_count,
                                                                 const VkBuffer* buffers,
                                                                 const VkDeviceSize* offsets) {
  proxy_CmdBindVertexBuffers(cmd, first_binding, binding_count, buffers, offsets);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers2(
    VkCommandBuffer cmd, uint32_t first_binding, uint32_t binding_count, const VkBuffer* buffers,
    const VkDeviceSize* offsets, const VkDeviceSize* sizes, const VkDeviceSize* strides) {
  proxy_CmdBindVertexBuffers2(cmd, first_binding, binding_count, buffers, offsets, sizes, strides);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers2EXT(
    VkCommandBuffer cmd, uint32_t first_binding, uint32_t binding_count, const VkBuffer* buffers,
    const VkDeviceSize* offsets, const VkDeviceSize* sizes, const VkDeviceSize* strides) {
  proxy_CmdBindVertexBuffers2(cmd, first_binding, binding_count, buffers, offsets, sizes, strides);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndirectCount(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  proxy_CmdDrawIndirectCount(cmd, buffer, offset, count_buffer, count_buffer_offset, max_draw_count,
                             stride);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndirectCountKHR(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  proxy_CmdDrawIndirectCount(cmd, buffer, offset, count_buffer, count_buffer_offset, max_draw_count,
                             stride);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexedIndirectCount(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  proxy_CmdDrawIndexedIndirectCount(cmd, buffer, offset, count_buffer, count_buffer_offset,
                                    max_draw_count, stride);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexedIndirectCountKHR(
    VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkBuffer count_buffer,
    VkDeviceSize count_buffer_offset, uint32_t max_draw_count, uint32_t stride) {
  proxy_CmdDrawIndexedIndirectCount(cmd, buffer, offset, count_buffer, count_buffer_offset,
                                    max_draw_count, stride);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateBuffer(
    VkDevice device, const VkBufferCreateInfo* ci, const VkAllocationCallbacks* allocator,
    VkBuffer* buffer) {
  return proxy_CreateBuffer(device, ci, allocator, buffer);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkDestroyBuffer(
    VkDevice device, VkBuffer buffer, const VkAllocationCallbacks* allocator) {
  proxy_DestroyBuffer(device, buffer, allocator);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkBindBufferMemory(
    VkDevice device, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize memory_offset) {
  return proxy_BindBufferMemory(device, buffer, memory, memory_offset);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkMapMemory(
    VkDevice device, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size,
    VkMemoryMapFlags flags, void** data) {
  return proxy_MapMemory(device, memory, offset, size, flags, data);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkUnmapMemory(VkDevice device,
                                                        VkDeviceMemory memory) {
  proxy_UnmapMemory(device, memory);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkUpdateDescriptorSets(
    VkDevice device, uint32_t write_count, const VkWriteDescriptorSet* writes, uint32_t copy_count,
    const VkCopyDescriptorSet* copies) {
  proxy_UpdateDescriptorSets(device, write_count, writes, copy_count, copies);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkCmdBindIndexBuffer(VkCommandBuffer cmd,
                                                               VkBuffer buffer,
                                                               VkDeviceSize offset,
                                                               VkIndexType index_type) {
  proxy_CmdBindIndexBuffer(cmd, buffer, offset, index_type);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue queue, uint32_t count,
                                                            const VkSubmitInfo* submits,
                                                            VkFence fence) {
  return proxy_QueueSubmit(queue, count, submits, fence);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit2(VkQueue queue, uint32_t count,
                                                             const VkSubmitInfo2* submits,
                                                             VkFence fence) {
  return proxy_QueueSubmit2(queue, count, submits, fence);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit2KHR(VkQueue queue, uint32_t count,
                                                                const VkSubmitInfo2* submits,
                                                                VkFence fence) {
  return proxy_QueueSubmit2(queue, count, submits, fence);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkQueuePresentKHR(
    VkQueue queue, const VkPresentInfoKHR* present_info) {
  return proxy_QueuePresentKHR(queue, present_info);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* allocator,
    VkSwapchainKHR* swapchain) {
  return proxy_CreateSwapchainKHR(device, ci, allocator, swapchain);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(
    VkDevice device, const VkMemoryAllocateInfo* ci, const VkAllocationCallbacks* allocator,
    VkDeviceMemory* memory) {
  return proxy_AllocateMemory(device, ci, allocator, memory);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkFreeMemory(
    VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* allocator) {
  proxy_FreeMemory(device, memory, allocator);
}

PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties(
    VkPhysicalDevice physical, VkPhysicalDeviceProperties* props) {
  proxy_GetPhysicalDeviceProperties(physical, props);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties2(
    VkPhysicalDevice physical, VkPhysicalDeviceProperties2* props) {
  proxy_GetPhysicalDeviceProperties2(physical, props);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties2KHR(
    VkPhysicalDevice physical, VkPhysicalDeviceProperties2* props) {
  proxy_GetPhysicalDeviceProperties2(physical, props);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures2(
    VkPhysicalDevice physical, VkPhysicalDeviceFeatures2* features) {
  proxy_GetPhysicalDeviceFeatures2(physical, features);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures2KHR(
    VkPhysicalDevice physical, VkPhysicalDeviceFeatures2* features) {
  proxy_GetPhysicalDeviceFeatures2(physical, features);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties2(
    VkPhysicalDevice physical, VkPhysicalDeviceMemoryProperties2* props) {
  proxy_GetPhysicalDeviceMemoryProperties2(physical, props);
}
PVRMINE_EXPORT VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties2KHR(
    VkPhysicalDevice physical, VkPhysicalDeviceMemoryProperties2* props) {
  proxy_GetPhysicalDeviceMemoryProperties2(physical, props);
}
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(
    VkPhysicalDevice physical, const char* layer_name, uint32_t* count,
    VkExtensionProperties* properties) {
  return proxy_EnumerateDeviceExtensionProperties(physical, layer_name, count, properties);
}

PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceFormatsKHR(
    VkPhysicalDevice physical, VkSurfaceKHR surface, uint32_t* count,
    VkSurfaceFormatKHR* formats) {
  return proxy_GetPhysicalDeviceSurfaceFormatsKHR(physical, surface, count, formats);
}

PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceFormats2KHR(
    VkPhysicalDevice physical, const VkPhysicalDeviceSurfaceInfo2KHR* info, uint32_t* count,
    VkSurfaceFormat2KHR* formats) {
  return proxy_GetPhysicalDeviceSurfaceFormats2KHR(physical, info, count, formats);
}

// ---------------------------------------------------------------------------
// ICD protocol
// ---------------------------------------------------------------------------
PVRMINE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL
vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t* version) {
  if (!version) return VK_ERROR_INITIALIZATION_FAILED;
  ensure_real_loaded();
  if (*version >= 5) {
    *version = 5;
  } else if (*version < 2) {
    log_line('W', "ICD loader interface version %u is older than 2", *version);
  }
  return VK_SUCCESS;
}

PVRMINE_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vk_icdGetInstanceProcAddr(VkInstance instance, const char* name) {
  if (!name) return nullptr;
  if (auto fn = find_entry(kInstanceEntries, sizeof(kInstanceEntries) / sizeof(kInstanceEntries[0]), name)) {
    return fn;
  }
  if (auto fn = find_entry(kDeviceEntries, sizeof(kDeviceEntries) / sizeof(kDeviceEntries[0]), name)) {
    return fn;
  }
  auto gipa = real_gipa();
  if (!gipa) return nullptr;
  return gipa(instance, name);
}

PVRMINE_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vk_icdGetPhysicalDeviceProcAddr(VkInstance instance, const char* name) {
  return reinterpret_cast<PFN_vkVoidFunction>(real_icd_gpdpa(instance, name));
}
