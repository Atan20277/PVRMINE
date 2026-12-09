// Minimal fake Vulkan implementation used only by tests/host/test_proxy.cpp.
//
// It is deliberately tiny: just enough entry points for the proxy to create an
// instance/device, capture a baseline, and forward the hooked calls. Counters
// prove that the proxy really called "down" instead of short-circuiting.

#include "vulkan/vulkan.h"

#include <cstring>

#include "fake_counters.h"

#define FAKE_EXPORT extern "C" __attribute__((visibility("default")))

namespace {

uint64_t g_counts[32] = {};

void bump(int which) {
  if (which >= 0 && which < 32) ++g_counts[which];
}

}  // namespace

extern "C" {
FAKE_EXPORT uint64_t pvrmine_fake_count(int which) {
  if (which < 0 || which >= 32) return 0;
  return g_counts[which];
}

FAKE_EXPORT void pvrmine_fake_reset() { std::memset(g_counts, 0, sizeof(g_counts)); }
}

namespace {

VKAPI_ATTR VkResult VKAPI_CALL fake_EnumerateInstanceVersion(uint32_t* version) {
  bump(FAKE_ENUM_VERSION);
  if (version) *version = VK_API_VERSION_1_0;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_CreateInstance(const VkInstanceCreateInfo* create_info,
                                                   const VkAllocationCallbacks* allocator,
                                                   VkInstance* instance) {
  (void)create_info;
  (void)allocator;
  bump(FAKE_CREATE_INSTANCE);
  if (instance) *instance = reinterpret_cast<VkInstance>(static_cast<uintptr_t>(0x1000));
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL fake_DestroyInstance(VkInstance instance,
                                                const VkAllocationCallbacks* allocator) {
  (void)instance;
  (void)allocator;
}

VKAPI_ATTR void VKAPI_CALL fake_GetPhysicalDeviceProperties(VkPhysicalDevice physical,
                                                            VkPhysicalDeviceProperties* props) {
  (void)physical;
  if (!props) return;
  std::memset(props, 0, sizeof(*props));
  std::strncpy(props->deviceName, "PVRMINE Fake BXM-8-256", sizeof(props->deviceName) - 1);
  props->vendorID = 0x1010;  // Imagination Technologies
  props->deviceID = 0x0b08;
  props->deviceType = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
  props->apiVersion = VK_API_VERSION_1_0;
  props->driverVersion = 0x01020304;
  props->limits.maxFramebufferWidth = 4096;
  props->limits.maxFramebufferHeight = 4096;
  props->limits.maxColorAttachments = 8;
  props->limits.maxStorageBufferRange = 128 * 1024 * 1024;
  props->limits.maxPerStageDescriptorSampledImages = 16;
  props->limits.maxPerStageDescriptorStorageImages = 4;
}

VKAPI_ATTR void VKAPI_CALL fake_GetPhysicalDeviceFeatures(VkPhysicalDevice physical,
                                                          VkPhysicalDeviceFeatures* features) {
  (void)physical;
  if (!features) return;
  std::memset(features, 0, sizeof(*features));
  features->shaderInt64 = VK_TRUE;
}

VKAPI_ATTR void VKAPI_CALL fake_GetPhysicalDeviceMemoryProperties(
    VkPhysicalDevice physical, VkPhysicalDeviceMemoryProperties* mem) {
  (void)physical;
  if (!mem) return;
  std::memset(mem, 0, sizeof(*mem));
  mem->memoryTypeCount = 1;
  mem->memoryHeapCount = 1;
  mem->memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  mem->memoryTypes[0].heapIndex = 0;
  mem->memoryHeaps[0].size = 1024ull * 1024 * 1024;
  mem->memoryHeaps[0].flags = 0;
}

VKAPI_ATTR void VKAPI_CALL fake_GetPhysicalDeviceQueueFamilyProperties(
    VkPhysicalDevice physical, uint32_t* count, VkQueueFamilyProperties* props) {
  (void)physical;
  if (!count) return;
  const uint32_t available = 1;
  if (!props) {
    *count = available;
    return;
  }
  const uint32_t write = *count < available ? *count : available;
  if (write) {
    std::memset(&props[0], 0, sizeof(props[0]));
    props[0].queueFlags = VK_QUEUE_GRAPHICS_BIT;
    props[0].queueCount = 1;
    props[0].minImageTransferGranularity = {1, 1, 1};
  }
  *count = write;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_EnumerateDeviceExtensionProperties(
    VkPhysicalDevice physical, const char* layer_name, uint32_t* count,
    VkExtensionProperties* properties) {
  (void)physical;
  (void)layer_name;
  (void)properties;
  if (count) *count = 0;
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL fake_GetPhysicalDeviceFormatProperties(
    VkPhysicalDevice physical, VkFormat format, VkFormatProperties* props) {
  (void)physical;
  (void)format;
  if (!props) return;
  std::memset(props, 0, sizeof(*props));
  props->optimalTilingFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                 VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                                 VK_FORMAT_FEATURE_TRANSFER_SRC_BIT |
                                 VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_GetPhysicalDeviceImageFormatProperties(
    VkPhysicalDevice physical, VkFormat format, VkImageType type, VkImageTiling tiling,
    VkImageUsageFlags usage, VkImageCreateFlags flags, VkImageFormatProperties* props) {
  (void)physical;
  (void)format;
  (void)type;
  (void)tiling;
  (void)usage;
  (void)flags;
  if (!props) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  std::memset(props, 0, sizeof(*props));
  props->sampleCounts = VK_SAMPLE_COUNT_1_BIT;
  props->maxExtent = {4096, 4096, 1};
  props->maxMipLevels = 12;
  props->maxArrayLayers = 256;
  props->maxResourceSize = 1024ull * 1024 * 1024;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_CreateDevice(VkPhysicalDevice physical,
                                                 const VkDeviceCreateInfo* create_info,
                                                 const VkAllocationCallbacks* allocator,
                                                 VkDevice* device) {
  (void)physical;
  (void)create_info;
  (void)allocator;
  bump(FAKE_CREATE_DEVICE);
  if (device) *device = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(0x2000));
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL fake_DestroyDevice(VkDevice device,
                                              const VkAllocationCallbacks* allocator) {
  (void)device;
  (void)allocator;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_CreateImage(VkDevice device, const VkImageCreateInfo* info,
                                                const VkAllocationCallbacks* allocator,
                                                VkImage* image) {
  (void)device;
  (void)info;
  (void)allocator;
  bump(FAKE_CREATE_IMAGE);
  if (image) *image = reinterpret_cast<VkImage>(static_cast<uintptr_t>(0x3000));
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL fake_DestroyImage(VkDevice device, VkImage image,
                                             const VkAllocationCallbacks* allocator) {
  (void)device;
  (void)image;
  (void)allocator;
  bump(FAKE_DESTROY_IMAGE);
}

VKAPI_ATTR VkResult VKAPI_CALL fake_CreateShaderModule(VkDevice device,
                                                       const VkShaderModuleCreateInfo* info,
                                                       const VkAllocationCallbacks* allocator,
                                                       VkShaderModule* module) {
  (void)device;
  (void)info;
  (void)allocator;
  bump(FAKE_CREATE_SHADER);
  if (module) *module = reinterpret_cast<VkShaderModule>(static_cast<uintptr_t>(0x4000));
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL fake_DestroyShaderModule(VkDevice device, VkShaderModule module,
                                                    const VkAllocationCallbacks* allocator) {
  (void)device;
  (void)module;
  (void)allocator;
  bump(FAKE_DESTROY_SHADER);
}

VKAPI_ATTR VkResult VKAPI_CALL fake_AllocateMemory(VkDevice device,
                                                   const VkMemoryAllocateInfo* info,
                                                   const VkAllocationCallbacks* allocator,
                                                   VkDeviceMemory* memory) {
  (void)device;
  (void)info;
  (void)allocator;
  bump(FAKE_ALLOCATE_MEMORY);
  if (memory) *memory = reinterpret_cast<VkDeviceMemory>(static_cast<uintptr_t>(0x5000));
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL fake_FreeMemory(VkDevice device, VkDeviceMemory memory,
                                           const VkAllocationCallbacks* allocator) {
  (void)device;
  (void)memory;
  (void)allocator;
  bump(FAKE_FREE_MEMORY);
}

VKAPI_ATTR void VKAPI_CALL fake_CmdPipelineBarrier(
    VkCommandBuffer cmd, VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage,
    VkDependencyFlags flags, uint32_t memory_count, const VkMemoryBarrier* memory,
    uint32_t buffer_count, const VkBufferMemoryBarrier* buffers, uint32_t image_count,
    const VkImageMemoryBarrier* images) {
  (void)cmd;
  (void)src_stage;
  (void)dst_stage;
  (void)flags;
  (void)memory_count;
  (void)memory;
  (void)buffer_count;
  (void)buffers;
  (void)image_count;
  (void)images;
  bump(FAKE_BARRIER);
}

VKAPI_ATTR void VKAPI_CALL fake_CmdPipelineBarrier2(VkCommandBuffer cmd,
                                                    const VkDependencyInfo* info) {
  (void)cmd;
  (void)info;
  bump(FAKE_BARRIER2);
}

VKAPI_ATTR VkResult VKAPI_CALL fake_QueueSubmit(VkQueue queue, uint32_t count,
                                                const VkSubmitInfo* submits, VkFence fence) {
  (void)queue;
  (void)count;
  (void)submits;
  (void)fence;
  bump(FAKE_SUBMIT);
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_QueueSubmit2(VkQueue queue, uint32_t count,
                                                 const VkSubmitInfo2* submits, VkFence fence) {
  (void)queue;
  (void)count;
  (void)submits;
  (void)fence;
  bump(FAKE_SUBMIT2);
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_QueuePresentKHR(VkQueue queue,
                                                    const VkPresentInfoKHR* info) {
  (void)queue;
  (void)info;
  bump(FAKE_PRESENT);
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL fake_CreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR* info,
    const VkAllocationCallbacks* allocator, VkSwapchainKHR* swapchain) {
  (void)device;
  (void)info;
  (void)allocator;
  bump(FAKE_SWAPCHAIN);
  if (swapchain) *swapchain = reinterpret_cast<VkSwapchainKHR>(static_cast<uintptr_t>(0x6000));
  return VK_SUCCESS;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_GetDeviceProcAddr(VkDevice device,
                                                               const char* name) {
  (void)device;
  if (!name) return nullptr;
  if (std::strcmp(name, "vkDestroyDevice") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_DestroyDevice);
  }
  if (std::strcmp(name, "vkCreateImage") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_CreateImage);
  }
  if (std::strcmp(name, "vkDestroyImage") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_DestroyImage);
  }
  if (std::strcmp(name, "vkCreateShaderModule") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_CreateShaderModule);
  }
  if (std::strcmp(name, "vkDestroyShaderModule") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_DestroyShaderModule);
  }
  if (std::strcmp(name, "vkAllocateMemory") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_AllocateMemory);
  }
  if (std::strcmp(name, "vkFreeMemory") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_FreeMemory);
  }
  if (std::strcmp(name, "vkCmdPipelineBarrier") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_CmdPipelineBarrier);
  }
  if (std::strcmp(name, "vkCmdPipelineBarrier2") == 0 ||
      std::strcmp(name, "vkCmdPipelineBarrier2KHR") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_CmdPipelineBarrier2);
  }
  if (std::strcmp(name, "vkQueueSubmit") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_QueueSubmit);
  }
  if (std::strcmp(name, "vkQueueSubmit2") == 0 || std::strcmp(name, "vkQueueSubmit2KHR") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_QueueSubmit2);
  }
  if (std::strcmp(name, "vkQueuePresentKHR") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_QueuePresentKHR);
  }
  if (std::strcmp(name, "vkCreateSwapchainKHR") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_CreateSwapchainKHR);
  }
  return nullptr;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_GetInstanceProcAddr(VkInstance instance,
                                                                 const char* name) {
  (void)instance;
  if (!name) return nullptr;
  if (std::strcmp(name, "vkEnumerateInstanceVersion") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_EnumerateInstanceVersion);
  }
  if (std::strcmp(name, "vkCreateInstance") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_CreateInstance);
  }
  if (std::strcmp(name, "vkDestroyInstance") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_DestroyInstance);
  }
  if (std::strcmp(name, "vkGetInstanceProcAddr") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetInstanceProcAddr);
  }
  if (std::strcmp(name, "vkGetDeviceProcAddr") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetDeviceProcAddr);
  }
  if (std::strcmp(name, "vkCreateDevice") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_CreateDevice);
  }
  if (std::strcmp(name, "vkGetPhysicalDeviceProperties") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetPhysicalDeviceProperties);
  }
  if (std::strcmp(name, "vkGetPhysicalDeviceFeatures") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetPhysicalDeviceFeatures);
  }
  if (std::strcmp(name, "vkGetPhysicalDeviceMemoryProperties") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetPhysicalDeviceMemoryProperties);
  }
  if (std::strcmp(name, "vkGetPhysicalDeviceQueueFamilyProperties") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetPhysicalDeviceQueueFamilyProperties);
  }
  if (std::strcmp(name, "vkEnumerateDeviceExtensionProperties") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_EnumerateDeviceExtensionProperties);
  }
  if (std::strcmp(name, "vkGetPhysicalDeviceFormatProperties") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetPhysicalDeviceFormatProperties);
  }
  if (std::strcmp(name, "vkGetPhysicalDeviceImageFormatProperties") == 0) {
    return reinterpret_cast<PFN_vkVoidFunction>(fake_GetPhysicalDeviceImageFormatProperties);
  }
  // Device functions are also reachable through GIPA, as on a real loader.
  return fake_GetDeviceProcAddr(VK_NULL_HANDLE, name);
}

}  // namespace

FAKE_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(
    VkInstance instance, const char* name) {
  return fake_GetInstanceProcAddr(instance, name);
}

FAKE_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t* version) {
  return fake_EnumerateInstanceVersion(version);
}
